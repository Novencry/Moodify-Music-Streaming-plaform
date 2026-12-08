#pragma once

#include <QList>
#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace moodify {

// Notification kinds shown in the title-bar bell popover. The popover
// groups items by kind (in this declaration order) with a divider
// between groups.
enum class NotificationCategory {
    NewRelease, // a followed artist released something new
    TopChart,   // a song hit / climbed the public Top Songs chart
    AppUpdate,  // a newer Moodify build exists on GitHub Releases
};

struct NotificationItem {
    QString id; // stable dedup key, e.g. "release:<collectionId>"
    NotificationCategory category = NotificationCategory::TopChart;
    QString title;    // headline, e.g. "New release from Nova Lane"
    QString subtitle; // second line, e.g. the song/album name
    // Primary click target: the album title for releases, the song
    // title for chart hits (empty for app updates).
    QString target;
    QString artist;
    // Cover art URL (largest iTunes image / Deezer cover), when the
    // source API provided one; empty for app updates. Shown on the
    // Windows toast (see WindowsToastNotifier).
    QString artworkUrl;
    qint64 createdSecs = 0; // epoch seconds when the notification appeared
    bool read = false;
};

// Windows toast activation relaunches the exe with a launch string that is
// split on whitespace, but notification ids contain spaces and '|' (they
// embed chart titles and artist names). The id therefore travels as
// base64url, which is a single token of [A-Za-z0-9_-].
inline constexpr char kNotificationLaunchPrefix[] = "--notification-id=";
// The full launch argument for `id`, e.g. "--notification-id=Y2hhcnQx".
QString notificationLaunchArgument(const QString &id);
// The id carried by a launch argument; empty when `argument` is not a
// notification launch argument or its payload is not valid base64url.
QString notificationIdFromLaunchArgument(const QString &argument);

// Builds the bell popover's notifications from public, keyless APIs:
//
//   * Top charts  — the iTunes Top Songs RSS feed for the user's
//     country (https://itunes.apple.com/{code}/rss/topsongs/limit=20/json,
//     the same feed CountryChartClient/CountryChartsManager read). A new
//     #1 or a song entering the top 5 it was not seen in before becomes
//     a notification.
//   * New releases — the iTunes Search API (entity=album) for each
//     followed (saved) artist; albums released in the last 30 days that
//     were not seen before become notifications. With no followed
//     artists yet, the Deezer chart albums
//     (https://api.deezer.com/chart/0/albums, release dates from
//     /album/{id}) are used instead, so the bell is never empty of real
//     data on a fresh install.
//   * App updates — fed by MainWindow from UpdateChecker (GitHub
//     Releases); see addUpdateNotification().
//
// Seen keys and the items themselves persist in QSettings
// (moodify/notifications/*), so an item notifies exactly once: first
// run seeds the seen sets (plus a single "#1" chart notification so the
// bell has something real to show), later refreshes only report
// changes. Refreshes run once shortly after startup and then every
// 6 hours, and on demand when the popover is opened. The Settings
// "Show announcements about new releases" toggle gates the network
// fetches (the bell is hidden while it is off); app-update items are
// still recorded and surface when it is turned back on.
class NotificationService : public QObject
{
    Q_OBJECT
public:
    explicit NotificationService(QNetworkAccessManager *network, QObject *parent = nullptr);

    QList<NotificationItem> notifications() const { return m_items; }
    int unreadCount() const;

    // Adds an item unless its id is empty or already present. Persists
    // and emits notificationsChanged()/unreadCountChanged().
    void addNotification(const NotificationItem &item);
    // App-update entry point (wired to UpdateChecker's
    // updateAvailable() by MainWindow).
    void addUpdateNotification(const QString &version);
    void markRead(const QString &id);
    void markAllRead();

    static QString categoryTitle(NotificationCategory category);

public slots:
    // Fetches the chart + releases now (no-op while a fetch of the same
    // source is already in flight, when announcements are disabled, or
    // without a network manager).
    void refresh();

signals:
    void notificationsChanged(const QList<NotificationItem> &items);
    void unreadCountChanged(int unread);
    // Emitted once per newly added item (never for duplicates or
    // items reloaded from disk); drives the Windows toast pop-up.
    void notificationAdded(const NotificationItem &item);

private:
    void loadItems();
    void persistItems() const;
    QStringList loadSeen(const QString &key) const;
    void saveSeen(const QString &key, const QStringList &seen) const;
    void emitChanged();

    void fetchChart();
    void onChartReply(QNetworkReply *reply, quint64 generation);
    void fetchReleases();
    void onArtistAlbumsReply(QNetworkReply *reply, const QString &artist,
                             quint64 generation);
    void fetchDeezerFallback(quint64 generation);
    void onDeezerChartReply(QNetworkReply *reply, quint64 generation);
    void onDeezerAlbumReply(QNetworkReply *reply, quint64 generation, int rank);

    QString countryCode() const;
    QStringList followedArtists() const;
    bool announcementsEnabled() const;

    static constexpr int kMaxItems = 30;
    static constexpr int kMaxSeen = 500;

    QNetworkAccessManager *m_network = nullptr;
    QList<NotificationItem> m_items;
    QNetworkReply *m_chartReply = nullptr;
    int m_pendingReplies = 0; // artist-album / Deezer replies in flight
    quint64 m_generation = 0;
    QTimer *m_refreshTimer = nullptr;
};

} // namespace moodify

Q_DECLARE_METATYPE(moodify::NotificationItem)
