#include "ListeningStats.h"

#include <QDateTime>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>

namespace moodify {

namespace {

QString statsKeyFor(const Track &track)
{
    return (track.artist.trimmed() + QLatin1Char('|') + track.title.trimmed()).toLower();
}

} // namespace

ListeningStats::ListeningStats(QObject *parent)
    : QObject(parent), m_connectionName(QStringLiteral("moodify-listening-stats"))
{
}

bool ListeningStats::ensureOpen() const
{
    if (m_openAttempted)
        return !m_disabled;
    m_openAttempted = true;

    QSqlDatabase database = QSqlDatabase::database(m_connectionName);
    if (!database.isValid()) {
        database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
        const QString directory =
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(directory);
        database.setDatabaseName(directory + QStringLiteral("/listening-stats.db"));
    }
    if (!database.open()) {
        qWarning() << "ListeningStats: could not open database:" << database.lastError().text();
        m_disabled = true;
        return false;
    }

    QSqlQuery query(database);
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
        "skipped INTEGER NOT NULL DEFAULT 0)"));
    if (!created) {
        qWarning() << "ListeningStats: could not create table:" << query.lastError().text();
        m_disabled = true;
        return false;
    }
    query.exec(QStringLiteral(
        "CREATE INDEX IF NOT EXISTS idx_plays_track_key ON plays(track_key)"));
    query.exec(QStringLiteral(
        "CREATE INDEX IF NOT EXISTS idx_plays_artist ON plays(artist)"));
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
        "INSERT INTO plays (track_key, title, artist, album, started_at, duration_sec) "
        "VALUES (?, ?, ?, ?, ?, ?)"));
    query.addBindValue(m_currentKey);
    query.addBindValue(track.title);
    query.addBindValue(track.artist);
    query.addBindValue(track.album);
    query.addBindValue(QDateTime::currentSecsSinceEpoch());
    query.addBindValue(track.durationSec);
    if (query.exec())
        m_currentRowId = query.lastInsertId().toLongLong();
}

void ListeningStats::finalizeCurrent(bool completedNaturally, double fractionPlayed)
{
    if (m_currentRowId <= 0 || m_disabled)
        return;
    const bool completed = completedNaturally || fractionPlayed >= 0.9;
    const bool skipped = !completed && m_currentDurationSec > 0 && fractionPlayed < 0.5;

    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "UPDATE plays SET completed = ?, skipped = ? WHERE id = ?"));
    query.addBindValue(completed ? 1 : 0);
    query.addBindValue(skipped ? 1 : 0);
    query.addBindValue(m_currentRowId);
    query.exec();

    m_currentRowId = -1;
    m_currentKey.clear();
    m_currentDurationSec = 0;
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

} // namespace moodify
