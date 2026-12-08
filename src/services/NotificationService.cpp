#include "NotificationService.h"

#include "SavedLibrary.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {

namespace {
constexpr QByteArray::Base64Options kIdEncoding =
    QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;
}

QString notificationLaunchArgument(const QString &id)
{
    return QLatin1String(kNotificationLaunchPrefix)
        + QString::fromLatin1(id.toUtf8().toBase64(kIdEncoding));
}

QString notificationIdFromLaunchArgument(const QString &argument)
{
    const QLatin1String prefix(kNotificationLaunchPrefix);
    if (!argument.startsWith(prefix))
        return {};
    const QByteArray payload = argument.mid(prefix.size()).toLatin1();
    const QByteArray::FromBase64Result decoded = QByteArray::fromBase64Encoding(
        payload, kIdEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded)
        return {};
    return QString::fromUtf8(*decoded);
}

namespace {

constexpr const char *kItemsKey = "moodify/notifications/items";
constexpr const char *kSeenChartKey = "moodify/notifications/seenChart";
constexpr const char *kSeenNumberOnesKey = "moodify/notifications/seenNumberOnes";
constexpr const char *kSeenReleasesKey = "moodify/notifications/seenReleases";
constexpr const char *kChartNumberOneKey = "moodify/notifications/chartNumberOne";

QNetworkRequest makeRequest(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0 (Windows)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    return request;
}

QString labelOf(const QJsonObject &object, const QString &key)
{
    return object.value(key).toObject().value(QStringLiteral("label")).toString().trimmed();
}

// Largest entry image from an iTunes RSS entry, bumped to 600x600
// (same rewrite CountryChartClient applies).
QString largestArtwork(const QJsonArray &images)
{
    QString bestUrl;
    int bestHeight = -1;
    for (const QJsonValue &value : images) {
        const QJsonObject image = value.toObject();
        const int height = image.value(QStringLiteral("attributes"))
                               .toObject()
                               .value(QStringLiteral("height"))
                               .toString()
                               .toInt();
        if (height >= bestHeight) {
            bestHeight = height;
            bestUrl = image.value(QStringLiteral("label")).toString().trimmed();
        }
    }
    return bestUrl.replace(QStringLiteral("170x170bb"), QStringLiteral("600x600bb"));
}

QString normalizeKey(const QString &title, const QString &artist)
{
    return (artist + QLatin1Char('|') + title).trimmed().toLower();
}

constexpr qint64 kReleaseWindowSecs = 30 * 86400;

bool isRecent(const QDateTime &date, QDateTime now)
{
    if (!date.isValid())
        return false;
    const qint64 ageSecs = date.secsTo(now);
    // Released within the window (allow a day of clock/format slack).
    return ageSecs >= -86400 && ageSecs <= kReleaseWindowSecs;
}

} // namespace

QString NotificationService::categoryTitle(NotificationCategory category)
{
    switch (category) {
    case NotificationCategory::NewRelease:
        return QStringLiteral("New releases");
    case NotificationCategory::TopChart:
        return QStringLiteral("Top charts");
    case NotificationCategory::AppUpdate:
        return QStringLiteral("App updates");
    }
    return QStringLiteral("Notifications");
}

NotificationService::NotificationService(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent)
    , m_network(network)
{
    loadItems();

    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(6 * 60 * 60 * 1000);
    connect(m_refreshTimer, &QTimer::timeout, this, &NotificationService::refresh);
    m_refreshTimer->start();
    // First fetch a few seconds after startup so launching stays snappy
    // (all requests are async either way).
    QTimer::singleShot(3000, this, [this] { refresh(); });
}

int NotificationService::unreadCount() const
{
    int count = 0;
    for (const NotificationItem &item : m_items) {
        if (!item.read)
            ++count;
    }
    return count;
}

bool NotificationService::announcementsEnabled() const
{
    return QSettings().value(QStringLiteral("moodify/settings/announcements"), true).toBool();
}

void NotificationService::addNotification(const NotificationItem &item)
{
    if (item.id.isEmpty())
        return;
    for (const NotificationItem &existing : m_items) {
        if (existing.id == item.id)
            return; // already notified
    }

    NotificationItem copy = item;
    if (copy.createdSecs <= 0)
        copy.createdSecs = QDateTime::currentSecsSinceEpoch();

    m_items.prepend(copy);
    while (m_items.size() > kMaxItems)
        m_items.removeLast();

    persistItems();
    emitChanged();
    emit notificationAdded(copy);
    qInfo() << "Notification:" << copy.title << "-" << copy.subtitle;
}

void NotificationService::addUpdateNotification(const QString &version)
{
    // Recorded even while announcements are off: the bell is hidden
    // then (TitleBar::setNotificationsEnabled) and the item surfaces
    // when announcements are re-enabled. Only the network fetches in
    // refresh() are gated by the toggle.
    if (version.trimmed().isEmpty())
        return;
    NotificationItem item;
    item.id = QStringLiteral("update:%1").arg(version.trimmed());
    item.category = NotificationCategory::AppUpdate;
    item.title = tr("Moodify %1 is available").arg(version.trimmed());
    item.subtitle = tr("Tap to download and install the update");
    addNotification(item);
}

void NotificationService::markRead(const QString &id)
{
    bool changed = false;
    for (NotificationItem &item : m_items) {
        if (item.id == id && !item.read) {
            item.read = true;
            changed = true;
        }
    }
    if (changed) {
        persistItems();
        emitChanged();
    }
}

void NotificationService::markAllRead()
{
    bool changed = false;
    for (NotificationItem &item : m_items) {
        if (!item.read) {
            item.read = true;
            changed = true;
        }
    }
    if (changed) {
        persistItems();
        emitChanged();
    }
}

void NotificationService::emitChanged()
{
    emit notificationsChanged(m_items);
    emit unreadCountChanged(unreadCount());
}

// ---------------------------------------------------------------------
// Persistence (QSettings, JSON strings — same pattern as the items
// PlayHistoryStore/SearchPage use for their JSON blobs)
// ---------------------------------------------------------------------

namespace {

NotificationCategory categoryFromName(const QString &name)
{
    if (name == QLatin1String("release"))
        return NotificationCategory::NewRelease;
    if (name == QLatin1String("update"))
        return NotificationCategory::AppUpdate;
    return NotificationCategory::TopChart;
}

QString categoryName(NotificationCategory category)
{
    switch (category) {
    case NotificationCategory::NewRelease:
        return QStringLiteral("release");
    case NotificationCategory::TopChart:
        return QStringLiteral("chart");
    case NotificationCategory::AppUpdate:
        return QStringLiteral("update");
    }
    return QStringLiteral("chart");
}

} // namespace

void NotificationService::loadItems()
{
    m_items.clear();
    const QString raw =
        QSettings().value(QLatin1String(kItemsKey)).toString();
    if (raw.isEmpty())
        return;
    const QJsonArray array = QJsonDocument::fromJson(raw.toUtf8()).array();
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        NotificationItem item;
        item.id = object.value(QStringLiteral("id")).toString();
        if (item.id.isEmpty())
            continue;
        item.category = categoryFromName(object.value(QStringLiteral("cat")).toString());
        item.title = object.value(QStringLiteral("title")).toString();
        item.subtitle = object.value(QStringLiteral("sub")).toString();
        item.target = object.value(QStringLiteral("target")).toString();
        item.artist = object.value(QStringLiteral("artist")).toString();
        item.artworkUrl = object.value(QStringLiteral("art")).toString();
        item.createdSecs = object.value(QStringLiteral("ts")).toVariant().toLongLong();
        item.read = object.value(QStringLiteral("read")).toBool();
        m_items.append(item);
    }
}

void NotificationService::persistItems() const
{
    QJsonArray array;
    for (const NotificationItem &item : m_items) {
        QJsonObject object;
        object.insert(QStringLiteral("id"), item.id);
        object.insert(QStringLiteral("cat"), categoryName(item.category));
        object.insert(QStringLiteral("title"), item.title);
        object.insert(QStringLiteral("sub"), item.subtitle);
        object.insert(QStringLiteral("target"), item.target);
        object.insert(QStringLiteral("artist"), item.artist);
        object.insert(QStringLiteral("art"), item.artworkUrl);
        object.insert(QStringLiteral("ts"), item.createdSecs);
        object.insert(QStringLiteral("read"), item.read);
        array.append(object);
    }
    QSettings settings;
    // Compact (single-line) JSON: QSettings on Windows cannot store
    // the default indented form's newlines reliably.
    settings.setValue(QLatin1String(kItemsKey),
                      QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
    settings.sync();
}

QStringList NotificationService::loadSeen(const QString &key) const
{
    const QString raw = QSettings().value(key).toString();
    if (raw.isEmpty())
        return {};
    QStringList seen;
    for (const QJsonValue &value : QJsonDocument::fromJson(raw.toUtf8()).array())
        seen.append(value.toString());
    return seen;
}

void NotificationService::saveSeen(const QString &key, const QStringList &seen) const
{
    QStringList capped = seen;
    while (capped.size() > kMaxSeen)
        capped.removeFirst();
    QJsonArray array;
    for (const QString &entry : capped)
        array.append(entry);
    QSettings settings;
    settings.setValue(key,
                      QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
    settings.sync();
}

// ---------------------------------------------------------------------
// Refresh: chart + releases
// ---------------------------------------------------------------------

void NotificationService::refresh()
{
    if (!m_network || m_chartReply || m_pendingReplies > 0)
        return;
    if (!announcementsEnabled())
        return;
    ++m_generation;
    fetchChart();
    fetchReleases();
}

QString NotificationService::countryCode() const
{
    const QString configured =
        QSettings().value(QStringLiteral("moodify/lastfm/country"),
                          QStringLiteral("philippines"))
            .toString()
            .trimmed()
            .toLower();
    if (configured.size() == 2) {
        bool letters = true;
        for (const QChar ch : configured)
            letters = letters && ch.isLetter();
        if (letters)
            return configured.toUpper();
    }

    static const QHash<QString, QString> codes = {
        {QStringLiteral("philippines"), QStringLiteral("PH")},
        {QStringLiteral("united states"), QStringLiteral("US")},
        {QStringLiteral("usa"), QStringLiteral("US")},
        {QStringLiteral("america"), QStringLiteral("US")},
        {QStringLiteral("united kingdom"), QStringLiteral("GB")},
        {QStringLiteral("uk"), QStringLiteral("GB")},
        {QStringLiteral("england"), QStringLiteral("GB")},
        {QStringLiteral("japan"), QStringLiteral("JP")},
        {QStringLiteral("south korea"), QStringLiteral("KR")},
        {QStringLiteral("korea"), QStringLiteral("KR")},
        {QStringLiteral("china"), QStringLiteral("CN")},
        {QStringLiteral("india"), QStringLiteral("IN")},
        {QStringLiteral("indonesia"), QStringLiteral("ID")},
        {QStringLiteral("canada"), QStringLiteral("CA")},
        {QStringLiteral("australia"), QStringLiteral("AU")},
        {QStringLiteral("germany"), QStringLiteral("DE")},
        {QStringLiteral("france"), QStringLiteral("FR")},
        {QStringLiteral("spain"), QStringLiteral("ES")},
        {QStringLiteral("italy"), QStringLiteral("IT")},
        {QStringLiteral("brazil"), QStringLiteral("BR")},
    };
    if (codes.contains(configured))
        return codes.value(configured);

    const QString name = QLocale::system().name();
    const int separator = name.lastIndexOf(QLatin1Char('_'));
    if (separator >= 0) {
        const QString code = name.mid(separator + 1).toUpper();
        if (code.size() == 2)
            return code;
    }
    return QStringLiteral("US");
}

void NotificationService::fetchChart()
{
    const QString code = countryCode();
    const QUrl url(QStringLiteral("https://itunes.apple.com/%1/rss/topsongs/limit=20/json")
                       .arg(code.toLower()));
    const quint64 generation = m_generation;
    m_chartReply = m_network->get(makeRequest(url));
    connect(m_chartReply, &QNetworkReply::finished, this,
            [this, reply = m_chartReply, generation] {
                if (m_chartReply == reply)
                    m_chartReply = nullptr;
                if (generation == m_generation)
                    onChartReply(reply, generation);
                reply->deleteLater();
            });
}

void NotificationService::onChartReply(QNetworkReply *reply, quint64 generation)
{
    Q_UNUSED(generation);
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "Notifications: chart fetch failed:" << reply->errorString();
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QJsonArray entries = document.object()
                                   .value(QStringLiteral("feed"))
                                   .toObject()
                                   .value(QStringLiteral("entry"))
                                   .toArray();
    if (entries.isEmpty())
        return;

    struct ChartEntry {
        QString key;
        QString title;
        QString artist;
        QString artworkUrl;
    };
    QVector<ChartEntry> chart;
    chart.reserve(entries.size());
    for (const QJsonValue &value : entries) {
        const QJsonObject entry = value.toObject();
        ChartEntry parsed;
        parsed.title = labelOf(entry, QStringLiteral("im:name"));
        parsed.artist = labelOf(entry, QStringLiteral("im:artist"));
        if (parsed.title.isEmpty())
            continue;
        const QString trackId = entry.value(QStringLiteral("id"))
                                    .toObject()
                                    .value(QStringLiteral("attributes"))
                                    .toObject()
                                    .value(QStringLiteral("im:id"))
                                    .toVariant()
                                    .toString();
        parsed.key = trackId.isEmpty() ? normalizeKey(parsed.title, parsed.artist)
                                       : QStringLiteral("id:%1").arg(trackId);
        parsed.artworkUrl =
            largestArtwork(entry.value(QStringLiteral("im:image")).toArray());
        chart.append(parsed);
    }
    if (chart.isEmpty())
        return;

    const QString code = countryCode();
    const QString countryName = QLocale(QStringLiteral("en_%1").arg(code))
                                    .nativeTerritoryName()
                                    .trimmed();
    const QString place = countryName.isEmpty() ? code : countryName;

    QSettings settings;
    const bool seeded = settings.contains(QLatin1String(kSeenChartKey));
    QStringList seen = loadSeen(QLatin1String(kSeenChartKey));
    QStringList seenNumberOnes = loadSeen(QLatin1String(kSeenNumberOnesKey));
    const QString previousNumberOne =
        settings.value(QLatin1String(kChartNumberOneKey)).toString();

    const ChartEntry &top = chart.first();
    const bool numberOneIsNew =
        !top.key.isEmpty() && top.key != previousNumberOne
        && !seenNumberOnes.contains(top.key);

    if (seeded && numberOneIsNew) {
        NotificationItem item;
        item.id = QStringLiteral("chart1:%1").arg(top.key);
        item.category = NotificationCategory::TopChart;
        item.title = tr("#1 in %1").arg(place);
        item.subtitle = QStringLiteral("%1 — %2").arg(top.title, top.artist);
        item.target = top.title;
        item.artist = top.artist;
        item.artworkUrl = top.artworkUrl;
        addNotification(item);
    } else if (!seeded) {
        // First run: seed silently, but surface the current #1 so the
        // bell has a real entry straight away.
        seenNumberOnes.append(top.key);
        NotificationItem item;
        item.id = QStringLiteral("chart1:%1").arg(top.key);
        item.category = NotificationCategory::TopChart;
        item.title = tr("#1 in %1").arg(place);
        item.subtitle = QStringLiteral("%1 — %2").arg(top.title, top.artist);
        item.target = top.title;
        item.artist = top.artist;
        item.artworkUrl = top.artworkUrl;
        addNotification(item);
    }
    if (!seenNumberOnes.contains(top.key))
        seenNumberOnes.append(top.key);

    // Songs entering the top 5 that we have never seen there before.
    // Capped at two per refresh so a reshuffle cannot flood the bell.
    int created = 0;
    if (seeded) {
        for (int rank = 1; rank < qMin(chart.size(), 5) && created < 2; ++rank) {
            const ChartEntry &entry = chart.at(rank);
            if (seen.contains(entry.key))
                continue;
            NotificationItem item;
            item.id = QStringLiteral("chart-entry:%1").arg(entry.key);
            item.category = NotificationCategory::TopChart;
            item.title = tr("Entered the Top 5 in %1").arg(place);
            item.subtitle = QStringLiteral("%1 — %2").arg(entry.title, entry.artist);
            item.target = entry.title;
            item.artist = entry.artist;
            item.artworkUrl = entry.artworkUrl;
            addNotification(item);
            ++created;
        }
    }

    for (const ChartEntry &entry : chart) {
        if (!seen.contains(entry.key))
            seen.append(entry.key);
    }
    saveSeen(QLatin1String(kSeenChartKey), seen);
    saveSeen(QLatin1String(kSeenNumberOnesKey), seenNumberOnes);
    settings.setValue(QLatin1String(kChartNumberOneKey), top.key);
}

// ---------------------------------------------------------------------
// New releases
// ---------------------------------------------------------------------

QStringList NotificationService::followedArtists() const
{
    QStringList artists;
    const auto appendArtist = [&artists](const QString &name) {
        const QString trimmed = name.trimmed();
        if (trimmed.isEmpty())
            return;
        for (const QString &existing : artists) {
            if (existing.compare(trimmed, Qt::CaseInsensitive) == 0)
                return;
        }
        artists.append(trimmed);
    };

    for (const QString &artist : SavedLibrary::instance()->artists())
        appendArtist(artist);
    for (const SavedAlbum &album : SavedLibrary::instance()->albums())
        appendArtist(album.artist);
    while (artists.size() > 6)
        artists.removeLast();
    return artists;
}

void NotificationService::fetchReleases()
{
    const QStringList artists = followedArtists();
    if (artists.isEmpty()) {
        fetchDeezerFallback(m_generation);
        return;
    }

    const quint64 generation = m_generation;
    for (const QString &artist : artists) {
        QUrl url(QStringLiteral("https://itunes.apple.com/search"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("term"), artist);
        query.addQueryItem(QStringLiteral("media"), QStringLiteral("music"));
        query.addQueryItem(QStringLiteral("entity"), QStringLiteral("album"));
        query.addQueryItem(QStringLiteral("attribute"), QStringLiteral("artistTerm"));
        query.addQueryItem(QStringLiteral("limit"), QStringLiteral("12"));
        url.setQuery(query);

        ++m_pendingReplies;
        QNetworkReply *reply = m_network->get(makeRequest(url));
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, artist, generation] {
                    --m_pendingReplies;
                    if (generation == m_generation)
                        onArtistAlbumsReply(reply, artist, generation);
                    reply->deleteLater();
                });
    }
}

void NotificationService::onArtistAlbumsReply(QNetworkReply *reply, const QString &artist,
                                              quint64 generation)
{
    Q_UNUSED(generation);
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "Notifications: album search for" << artist
                   << "failed:" << reply->errorString();
        return;
    }

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray results = document.object().value(QStringLiteral("results")).toArray();
    if (results.isEmpty())
        return;

    QStringList seen = loadSeen(QLatin1String(kSeenReleasesKey));
    const QDateTime now = QDateTime::currentDateTimeUtc();

    for (const QJsonValue &value : results) {
        const QJsonObject album = value.toObject();
        const QString collectionId =
            album.value(QStringLiteral("collectionId")).toVariant().toString();
        if (collectionId.isEmpty())
            continue;
        if (!seen.contains(collectionId))
            seen.append(collectionId);

        const QString artistName = album.value(QStringLiteral("artistName")).toString().trimmed();
        const QString albumName = album.value(QStringLiteral("collectionName")).toString().trimmed();
        const QDateTime releaseDate = QDateTime::fromString(
            album.value(QStringLiteral("releaseDate")).toString(), Qt::ISODate);
        if (albumName.isEmpty() || !isRecent(releaseDate, now))
            continue;
        // attribute=artistTerm can still surface features/compilations by
        // other artists; only notify for this artist's own releases.
        if (!artistName.isEmpty()
            && !artistName.contains(artist, Qt::CaseInsensitive)
            && !artist.contains(artistName, Qt::CaseInsensitive))
            continue;

        NotificationItem item;
        item.id = QStringLiteral("release:%1").arg(collectionId);
        item.category = NotificationCategory::NewRelease;
        item.title = tr("New release from %1").arg(artistName.isEmpty() ? artist : artistName);
        item.subtitle = QStringLiteral("%1 · %2")
                            .arg(albumName,
                                 QLocale().toString(releaseDate, QStringLiteral("MMM d, yyyy")));
        item.target = albumName;
        item.artist = artistName.isEmpty() ? artist : artistName;
        item.artworkUrl =
            album.value(QStringLiteral("artworkUrl100"))
                .toString()
                .trimmed()
                .replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));
        addNotification(item);
    }

    saveSeen(QLatin1String(kSeenReleasesKey), seen);
}

void NotificationService::fetchDeezerFallback(quint64 generation)
{
    ++m_pendingReplies;
    QNetworkReply *reply = m_network->get(makeRequest(
        QUrl(QStringLiteral("https://api.deezer.com/chart/0/albums?limit=5"))));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        --m_pendingReplies;
        if (generation == m_generation)
            onDeezerChartReply(reply, generation);
        reply->deleteLater();
    });
}

void NotificationService::onDeezerChartReply(QNetworkReply *reply, quint64 generation)
{
    Q_UNUSED(generation);
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "Notifications: Deezer chart fetch failed:" << reply->errorString();
        return;
    }

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray data = document.object().value(QStringLiteral("data")).toArray();
    QStringList seen = loadSeen(QLatin1String(kSeenReleasesKey));

    int rank = 0;
    for (const QJsonValue &value : data) {
        const QJsonObject album = value.toObject();
        const QString id = album.value(QStringLiteral("id")).toVariant().toString();
        if (id.isEmpty() || seen.contains(QStringLiteral("deezer:%1").arg(id))) {
            ++rank;
            continue;
        }
        seen.append(QStringLiteral("deezer:%1").arg(id));
        ++m_pendingReplies;
        const int albumRank = rank;
        QNetworkReply *albumReply = m_network->get(makeRequest(
            QUrl(QStringLiteral("https://api.deezer.com/album/%1").arg(id))));
        connect(albumReply, &QNetworkReply::finished, this,
                [this, albumReply, albumRank] {
                    --m_pendingReplies;
                    onDeezerAlbumReply(albumReply, m_generation, albumRank);
                    albumReply->deleteLater();
                });
        ++rank;
    }
    saveSeen(QLatin1String(kSeenReleasesKey), seen);
}

void NotificationService::onDeezerAlbumReply(QNetworkReply *reply, quint64 generation, int rank)
{
    Q_UNUSED(generation);
    if (reply->error() != QNetworkReply::NoError)
        return;

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonObject album = document.object();
    const QString id = album.value(QStringLiteral("id")).toVariant().toString();
    const QString title = album.value(QStringLiteral("title")).toString().trimmed();
    const QString artist = album.value(QStringLiteral("artist"))
                               .toObject()
                               .value(QStringLiteral("name"))
                               .toString()
                               .trimmed();
    if (id.isEmpty() || title.isEmpty())
        return;

    const QDateTime releaseDate = QDateTime::fromString(
        album.value(QStringLiteral("release_date")).toString(), QStringLiteral("yyyy-MM-dd"));
    const QDateTime now = QDateTime::currentDateTime();

    NotificationItem item;
    item.target = title;
    item.artist = artist;
    item.artworkUrl = album.value(QStringLiteral("cover_big")).toString().trimmed();
    if (item.artworkUrl.isEmpty())
        item.artworkUrl = album.value(QStringLiteral("cover_medium")).toString().trimmed();
    if (isRecent(releaseDate, now)) {
        item.id = QStringLiteral("release:deezer:%1").arg(id);
        item.category = NotificationCategory::NewRelease;
        item.title = tr("New release from %1").arg(artist);
        item.subtitle = QStringLiteral("%1 · %2")
                            .arg(title,
                                 QLocale().toString(releaseDate, QStringLiteral("MMM d, yyyy")));
    } else if (rank == 0) {
        item.id = QStringLiteral("deezer-chart:%1").arg(id);
        item.category = NotificationCategory::TopChart;
        item.title = tr("Trending album");
        item.subtitle = QStringLiteral("%1 — %2").arg(title, artist);
    } else {
        return; // older chart albums below #1 are not news
    }
    addNotification(item);
}

} // namespace moodify
