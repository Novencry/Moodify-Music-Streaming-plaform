#include "ListeningStats.h"

#include "TrackRegistry.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>

namespace moodify {

namespace {

QString statsKeyFor(const Track &track)
{
    return (track.artist.trimmed() + QLatin1Char('|') + track.title.trimmed()).toLower();
}

} // namespace

ListeningStats::ListeningStats(QObject *parent)
    : ListeningStats(QString(), parent)
{
}

ListeningStats::ListeningStats(const QString &databasePath, QObject *parent)
    : QObject(parent), m_databasePath(databasePath)
{
    m_connectionName = m_databasePath.isEmpty()
        ? QStringLiteral("moodify-listening-stats")
        : QStringLiteral("moodify-listening-stats-%1")
              .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    // No aboutToQuit close here: the owner registers one after its
    // finalize-the-current-play handler, so the last write lands before
    // the connection closes (see PlayerController's constructor).
}

ListeningStats::~ListeningStats()
{
    closeDatabase();
}

void ListeningStats::closeDatabase()
{
    if (!QCoreApplication::instance())
        return;
    if (QSqlDatabase::contains(m_connectionName)) {
        {
            QSqlDatabase database = QSqlDatabase::database(m_connectionName);
            database.close();
        }
        QSqlDatabase::removeDatabase(m_connectionName);
    }
}

QString ListeningStats::databasePathFor(const QString &explicitPath)
{
    if (!explicitPath.isEmpty())
        return explicitPath;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
           + QStringLiteral("/listening-stats.db");
}

bool ListeningStats::ensureOpen() const
{
    if (m_openAttempted)
        return !m_disabled;
    m_openAttempted = true;

    QSqlDatabase database = QSqlDatabase::database(m_connectionName);
    if (!database.isValid()) {
        database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
        const QString path = databasePathFor(m_databasePath);
        QDir().mkpath(QFileInfo(path).absolutePath());
        database.setDatabaseName(path);
    }
    if (!database.open()) {
        qWarning() << "ListeningStats: could not open database:" << database.lastError().text();
        m_disabled = true;
        return false;
    }

    QSqlQuery query(database);
    query.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    query.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    const bool created = query.exec(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS plays ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT, "
        "track_key TEXT NOT NULL, "
        "title TEXT, "
        "artist TEXT, "
        "album TEXT, "
        "started_at INTEGER NOT NULL, "
        "duration_sec INTEGER NOT NULL DEFAULT 0, "
        "completed INTEGER NOT NULL DEFAULT 0, "
        "skipped INTEGER NOT NULL DEFAULT 0, "
        "listened_sec INTEGER NOT NULL DEFAULT 0, "
        "artwork_url TEXT, "
        "cover_key TEXT)"));
    if (!created) {
        qWarning() << "ListeningStats: could not create table:" << query.lastError().text();
        m_disabled = true;
        return false;
    }
    // Migration for databases created before listened_sec/artwork existed.
    {
        QStringList columns;
        QSqlQuery info(database);
        if (info.exec(QStringLiteral("PRAGMA table_info(plays)"))) {
            while (info.next())
                columns.append(info.value(1).toString());
        }
        const auto addColumn = [&database, &columns](const QString &statement,
                                                      const QString &name) {
            if (!columns.contains(name)) {
                QSqlQuery alter(database);
                alter.exec(statement);
            }
        };
        addColumn(QStringLiteral("ALTER TABLE plays ADD COLUMN listened_sec INTEGER NOT NULL DEFAULT 0"),
                  QStringLiteral("listened_sec"));
        addColumn(QStringLiteral("ALTER TABLE plays ADD COLUMN artwork_url TEXT"),
                  QStringLiteral("artwork_url"));
        addColumn(QStringLiteral("ALTER TABLE plays ADD COLUMN cover_key TEXT"),
                  QStringLiteral("cover_key"));
    }
    query.exec(QStringLiteral(
        "CREATE INDEX IF NOT EXISTS idx_plays_track_key ON plays(track_key)"));
    query.exec(QStringLiteral(
        "CREATE INDEX IF NOT EXISTS idx_plays_artist ON plays(artist)"));
    // Expression index so the lower(artist) scoring query can use it.
    query.exec(QStringLiteral(
        "CREATE INDEX IF NOT EXISTS idx_plays_artist_lower ON plays(lower(artist))"));
    return true;
}

void ListeningStats::recordStart(const Track &track)
{
    if (track.title.trimmed().isEmpty() || !ensureOpen())
        return;
    if (m_currentKey == statsKeyFor(track) && m_currentRowId > 0)
        return;

    m_currentKey = statsKeyFor(track);
    m_currentDurationSec = track.durationSec;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "INSERT INTO plays (track_key, title, artist, album, started_at, duration_sec, "
        "artwork_url, cover_key) VALUES (?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(m_currentKey);
    query.addBindValue(track.title);
    query.addBindValue(track.artist);
    query.addBindValue(track.album);
    query.addBindValue(QDateTime::currentSecsSinceEpoch());
    query.addBindValue(track.durationSec);
    query.addBindValue(track.artworkUrl);
    query.addBindValue(track.coverKey);
    if (query.exec())
        m_currentRowId = query.lastInsertId().toLongLong();
}

void ListeningStats::finalizeCurrent(bool completedNaturally, double fractionPlayed)
{
    if (m_currentRowId <= 0 || m_disabled)
        return;
    const bool completed = completedNaturally || fractionPlayed >= 0.9;
    const bool skipped = !completed && m_currentDurationSec > 0 && fractionPlayed < 0.5;
    const int listenedSec = m_currentDurationSec > 0
        ? int(qBound(0.0, fractionPlayed, 1.0) * double(m_currentDurationSec))
        : 0;

    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "UPDATE plays SET completed = ?, skipped = ?, listened_sec = ? WHERE id = ?"));
    query.addBindValue(completed ? 1 : 0);
    query.addBindValue(skipped ? 1 : 0);
    query.addBindValue(listenedSec);
    query.addBindValue(m_currentRowId);
    query.exec();

    m_currentRowId = -1;
    m_currentKey.clear();
    m_currentDurationSec = 0;
    emit statsChanged();
}

int ListeningStats::scoringBonus(const Track &track) const
{
    if (!ensureOpen())
        return 0;
    const QString key = statsKeyFor(track);
    const QString artist = track.artist.trimmed().toLower();
    if (key.isEmpty())
        return 0;

    int bonus = 0;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));

    query.prepare(QStringLiteral(
        "SELECT COUNT(*), COALESCE(SUM(skipped), 0) FROM plays WHERE track_key = ?"));
    query.addBindValue(key);
    if (query.exec() && query.next()) {
        const int plays = query.value(0).toInt();
        const int skips = query.value(1).toInt();
        bonus += qMin(12, plays * 2);
        if (plays >= 3 && skips * 5 >= plays * 3)
            bonus -= 15;
    }

    if (!artist.isEmpty()) {
        query.prepare(QStringLiteral(
            "SELECT COUNT(*), COALESCE(SUM(skipped), 0) FROM plays "
            "WHERE lower(artist) = ?"));
        query.addBindValue(artist);
        if (query.exec() && query.next()) {
            const int artistPlays = query.value(0).toInt();
            const int artistSkips = query.value(1).toInt();
            if (artistPlays >= 5 && artistSkips * 10 >= artistPlays * 7)
                bonus -= 10;
        }
    }
    return bonus;
}

QVector<int> ListeningStats::scoringBonuses(const QVector<Track> &tracks) const
{
    QVector<int> result(tracks.size(), 0);
    if (!ensureOpen() || tracks.isEmpty())
        return result;

    QStringList trackKeys;
    QStringList artists;
    trackKeys.reserve(tracks.size());
    artists.reserve(tracks.size());
    for (const Track &track : tracks) {
        trackKeys.append(statsKeyFor(track));
        artists.append(track.artist.trimmed().toLower());
    }

    const auto placeholders = [](int count) {
        QStringList marks;
        marks.reserve(count);
        for (int i = 0; i < count; ++i)
            marks.append(QStringLiteral("?"));
        return marks.join(QLatin1Char(','));
    };

    QHash<QString, int> trackBonus;
    QHash<QString, int> artistPenalty;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));

    query.prepare(QStringLiteral(
                      "SELECT track_key, COUNT(*), COALESCE(SUM(skipped), 0) FROM plays "
                      "WHERE track_key IN (%1) GROUP BY track_key")
                      .arg(placeholders(trackKeys.size())));
    for (const QString &key : trackKeys)
        query.addBindValue(key);
    if (query.exec()) {
        while (query.next()) {
            const int plays = query.value(1).toInt();
            const int skips = query.value(2).toInt();
            int bonus = qMin(12, plays * 2);
            if (plays >= 3 && skips * 5 >= plays * 3)
                bonus -= 15;
            trackBonus.insert(query.value(0).toString(), bonus);
        }
    }

    query.prepare(QStringLiteral(
                      "SELECT lower(artist) AS a, COUNT(*), COALESCE(SUM(skipped), 0) "
                      "FROM plays WHERE lower(artist) IN (%1) GROUP BY a")
                      .arg(placeholders(artists.size())));
    for (const QString &artist : artists)
        query.addBindValue(artist);
    if (query.exec()) {
        while (query.next()) {
            const int artistPlays = query.value(1).toInt();
            const int artistSkips = query.value(2).toInt();
            artistPenalty.insert(query.value(0).toString(),
                                 (artistPlays >= 5 && artistSkips * 10 >= artistPlays * 7)
                                     ? -10
                                     : 0);
        }
    }

    for (int i = 0; i < tracks.size(); ++i) {
        result[i] = trackBonus.value(trackKeys.at(i), 0)
                    + artistPenalty.value(artists.at(i), 0);
    }
    return result;
}

namespace {

// A play counts toward the charts once the listener actually heard a
// meaningful chunk of it: completed, or >= 30 s listened. Rows from
// before listened_sec existed (0 with no skip recorded and not the
// in-progress row) were half-listened-or-better when finalized, so
// they still count. The in-progress row never counts until finalized.
QString qualifiedPlaySql(qint64 currentRowId)
{
    return QStringLiteral(
        "(completed = 1 OR listened_sec >= 30 "
        "OR (listened_sec = 0 AND skipped = 0 AND id <> %1))")
        .arg(currentRowId);
}

const char *kListenedSecSql =
    "CASE WHEN listened_sec > 0 THEN listened_sec "
    "WHEN completed = 1 THEN duration_sec ELSE 0 END";

} // namespace

QVector<TopTrack> ListeningStats::topTracks(int limit, qint64 sinceSecs) const
{
    QVector<TopTrack> result;
    if (limit <= 0 || !ensureOpen())
        return result;

    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
                      "SELECT title, artist, album, artwork_url, cover_key, "
                      "MAX(duration_sec), MAX(started_at), COUNT(*), "
                      "COALESCE(SUM(%2), 0) "
                      "FROM plays WHERE started_at >= ? AND %1 "
                      "GROUP BY track_key "
                      "ORDER BY COUNT(*) DESC, COALESCE(SUM(%2), 0) DESC, MAX(started_at) DESC "
                      "LIMIT ?")
                      .arg(qualifiedPlaySql(m_currentRowId),
                           QString::fromLatin1(kListenedSecSql)));
    query.addBindValue(sinceSecs);
    query.addBindValue(limit);
    if (!query.exec())
        return result;

    while (query.next()) {
        TopTrack row;
        row.track.title = query.value(0).toString();
        row.track.artist = query.value(1).toString();
        row.track.album = query.value(2).toString();
        row.track.artworkUrl = query.value(3).toString();
        row.track.coverKey = query.value(4).toString();
        row.track.durationSec = query.value(5).toInt();
        row.lastPlayed = query.value(6).toLongLong();
        row.plays = query.value(7).toInt();
        row.listenedSec = query.value(8).toInt();
        if (row.track.title.trimmed().isEmpty())
            continue;

        // Prefer the freshest registered copy (artwork/colors) for
        // this song when the session has seen it.
        for (const Track &known : TrackRegistry::instance()->tracksByArtist(row.track.artist)) {
            if (known.title.compare(row.track.title, Qt::CaseInsensitive) == 0) {
                row.track = known;
                break;
            }
        }
        ensureDisplayData(row.track);
        row.track.playCount = row.plays;
        result.append(row);
    }
    return result;
}

QVector<TopArtist> ListeningStats::topArtists(int limit, qint64 sinceSecs) const
{
    QVector<TopArtist> result;
    if (limit <= 0 || !ensureOpen())
        return result;

    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
                      "SELECT MAX(artist), COUNT(*), COALESCE(SUM(%2), 0) "
                      "FROM plays WHERE started_at >= ? AND %1 "
                      "AND artist IS NOT NULL AND TRIM(artist) <> '' "
                      "GROUP BY lower(artist) "
                      "ORDER BY COUNT(*) DESC, COALESCE(SUM(%2), 0) DESC LIMIT ?")
                      .arg(qualifiedPlaySql(m_currentRowId),
                           QString::fromLatin1(kListenedSecSql)));
    query.addBindValue(sinceSecs);
    query.addBindValue(limit);
    if (!query.exec())
        return result;

    while (query.next()) {
        TopArtist row;
        row.name = query.value(0).toString().trimmed();
        row.plays = query.value(1).toInt();
        row.listenedSec = query.value(2).toInt();
        if (!row.name.isEmpty())
            result.append(row);
    }
    return result;
}

int ListeningStats::totalPlays(qint64 sinceSecs) const
{
    if (!ensureOpen())
        return 0;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("SELECT COUNT(*) FROM plays WHERE started_at >= ?"));
    query.addBindValue(sinceSecs);
    return (query.exec() && query.next()) ? query.value(0).toInt() : 0;
}

int ListeningStats::totalListenedSec(qint64 sinceSecs) const
{
    if (!ensureOpen())
        return 0;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("SELECT COALESCE(SUM(%1), 0) FROM plays WHERE started_at >= ?")
                      .arg(QString::fromLatin1(kListenedSecSql)));
    query.addBindValue(sinceSecs);
    return (query.exec() && query.next()) ? query.value(0).toInt() : 0;
}

} // namespace moodify
