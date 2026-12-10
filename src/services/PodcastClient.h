#pragma once

#include "LocalLibrary.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QQueue>

class QNetworkReply;

namespace moodify {

// RSS podcast subscriptions: fetches feeds, keeps episodes in
// LocalLibrary, and (for subscriptions with auto-download on) downloads
// the newest undownloaded episodes to the app-data podcasts directory.
// Owned by Backend (lazy getter); the LocalLibrary is injectable for
// tests. All network work is async behind the signals below.
class PodcastClient : public QObject
{
    Q_OBJECT
public:
    explicit PodcastClient(LocalLibrary *library = nullptr, QObject *parent = nullptr);

    void subscribe(const QString &feedUrl);
    void refresh(const QString &feedUrl);
    void refreshAll();
    void downloadEpisode(const PodcastEpisode &episode);

signals:
    void subscriptionsChanged();
    void feedLoadFailed(const QString &feedUrl, const QString &error);
    void episodeDownloaded(const QString &feedUrl, const QString &guid);
    void episodeDownloadFailed(const QString &feedUrl, const QString &guid,
                               const QString &error);

private:
    void fetchFeed(const QString &feedUrl);
    void onFeedFinished(QNetworkReply *reply, const QString &feedUrl);
    void startNextDownload();
    QString podcastDir() const;

    LocalLibrary *m_library = nullptr;
    QNetworkAccessManager m_network;
    QQueue<PodcastEpisode> m_downloadQueue;
    bool m_downloadActive = false;
    PodcastEpisode m_activeDownload;
    class QSaveFile *m_downloadFile = nullptr;
    QNetworkReply *m_downloadReply = nullptr;
};

} // namespace moodify
