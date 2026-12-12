#include "PodcastClient.h"

#include "PodcastRss.h"

#include <algorithm>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace moodify {
namespace {

constexpr int kMaxAutoDownloadsPerRefresh = 3;

QString fileExtensionForUrl(const QUrl &url)
{
    const QString suffix = QFileInfo(url.path()).suffix().toLower();
    static const QStringList known = {QStringLiteral("mp3"), QStringLiteral("m4a"),
                                      QStringLiteral("aac"), QStringLiteral("ogg"),
                                      QStringLiteral("opus"), QStringLiteral("wav")};
    return known.contains(suffix) ? suffix : QStringLiteral("mp3");
}

} // namespace

PodcastClient::PodcastClient(LocalLibrary *library, QObject *parent)
    : QObject(parent)
    , m_library(library ? library : LocalLibrary::instance())
{
}

QString PodcastClient::podcastDir() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/podcasts");
    QDir().mkpath(dir);
    return dir;
}

void PodcastClient::subscribe(const QString &feedUrl)
{
    fetchFeed(feedUrl);
}

void PodcastClient::refresh(const QString &feedUrl)
{
    fetchFeed(feedUrl);
}

void PodcastClient::refreshAll()
{
    for (const PodcastSubscription &sub : m_library->podcastSubscriptions())
        fetchFeed(sub.feedUrl);
}

void PodcastClient::fetchFeed(const QString &feedUrl)
{
    const QUrl url(feedUrl);
    if (!url.isValid() || (url.scheme() != QStringLiteral("http")
                            && url.scheme() != QStringLiteral("https"))) {
        emit feedLoadFailed(feedUrl, tr("Not a valid http(s) feed URL"));
        return;
    }
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/3.x podcast client"));
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, feedUrl] {
        onFeedFinished(reply, feedUrl);
    });
}

void PodcastClient::onFeedFinished(QNetworkReply *reply, const QString &feedUrl)
{
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        emit feedLoadFailed(feedUrl, reply->errorString());
        return;
    }
    PodcastFeed feed;
    QString error;
    if (!parsePodcastRss(reply->readAll(), &feed, &error)) {
        emit feedLoadFailed(feedUrl, tr("Could not parse feed: %1").arg(error));
        return;
    }

    // NB: podcastSubscriptions() returns by value -- iterators taken from
    // two separate calls would be mismatched (the bug class behind the
    // taste-feedback startup crash fixed in a72b421). Bind one snapshot.
    const auto existingSubscriptions = m_library->podcastSubscriptions();
    const bool wasSubscribed = std::any_of(
        existingSubscriptions.cbegin(), existingSubscriptions.cend(),
        [&feedUrl](const PodcastSubscription &sub) { return sub.feedUrl == feedUrl; });
    m_library->addPodcastSubscription(
        feedUrl, feed.title.isEmpty() ? feedUrl : feed.title, feed.artworkUrl);
    m_library->touchPodcastChecked(feedUrl, QDateTime::currentDateTime().toSecsSinceEpoch());

    QVector<PodcastEpisode> episodes;
    episodes.reserve(feed.episodes.size());
    for (const PodcastRssEpisode &parsed : feed.episodes) {
        PodcastEpisode episode;
        episode.feedUrl = feedUrl;
        episode.guid = parsed.guid;
        episode.title = parsed.title;
        episode.audioUrl = parsed.audioUrl;
        episode.durationSec = parsed.durationSec;
        episode.publishedAt = parsed.publishedAt;
        episodes.append(episode);
    }
    m_library->upsertPodcastEpisodes(feedUrl, episodes);
    emit subscriptionsChanged();

    // Auto-download: newest few undownloaded episodes for opted-in feeds
    // (never the whole back catalog in one refresh).
    const auto subs = m_library->podcastSubscriptions();
    const auto it = std::find_if(subs.cbegin(), subs.cend(),
                                 [&feedUrl](const PodcastSubscription &sub) {
                                     return sub.feedUrl == feedUrl;
                                 });
    if (it != subs.cend() && it->autoDownload) {
        int queued = 0;
        for (const PodcastEpisode &episode : m_library->podcastEpisodes(feedUrl)) {
            if (queued >= kMaxAutoDownloadsPerRefresh)
                break;
            if (episode.localFile.isEmpty() || !QFile::exists(episode.localFile)) {
                downloadEpisode(episode);
                ++queued;
            }
        }
    }
    Q_UNUSED(wasSubscribed);
}

void PodcastClient::downloadEpisode(const PodcastEpisode &episode)
{
    if (episode.audioUrl.isEmpty() || episode.guid.isEmpty())
        return;
    const QString scheme = QUrl(episode.audioUrl).scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https")) {
        emit episodeDownloadFailed(episode.feedUrl, episode.guid,
                                   tr("Unsupported episode URL"));
        return;
    }
    const auto sameEpisode = [&episode](const PodcastEpisode &other) {
        return other.feedUrl == episode.feedUrl && other.guid == episode.guid;
    };
    if ((m_downloadActive && sameEpisode(m_activeDownload))
        || std::any_of(m_downloadQueue.cbegin(), m_downloadQueue.cend(), sameEpisode))
        return;
    m_downloadQueue.enqueue(episode);
    startNextDownload();
}

void PodcastClient::startNextDownload()
{
    if (m_downloadActive || m_downloadQueue.isEmpty())
        return;
    m_activeDownload = m_downloadQueue.dequeue();
    m_downloadActive = true;

    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(m_activeDownload.guid.toUtf8(), QCryptographicHash::Sha1)
            .toHex());
    const QString path = podcastDir() + QLatin1Char('/')
        + hash + QLatin1Char('.') + fileExtensionForUrl(QUrl(m_activeDownload.audioUrl));
    m_downloadFile = new QSaveFile(path, this);
    if (!m_downloadFile->open(QIODevice::WriteOnly)) {
        emit episodeDownloadFailed(m_activeDownload.feedUrl, m_activeDownload.guid,
                                   tr("Could not create download file"));
        m_downloadFile->deleteLater();
        m_downloadFile = nullptr;
        m_downloadActive = false;
        startNextDownload();
        return;
    }

    QNetworkRequest request(QUrl(m_activeDownload.audioUrl));
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/3.x podcast client"));
    m_downloadReply = m_network.get(request);
    connect(m_downloadReply, &QNetworkReply::readyRead, this, [this] {
        if (m_downloadFile && m_downloadReply)
            m_downloadFile->write(m_downloadReply->readAll());
    });
    connect(m_downloadReply, &QNetworkReply::finished, this, [this, path] {
        QNetworkReply *reply = m_downloadReply;
        m_downloadReply = nullptr;
        const bool ok = reply->error() == QNetworkReply::NoError && m_downloadFile
            && m_downloadFile->commit();
        const QString error = reply->errorString();
        if (m_downloadFile) {
            if (!ok)
                m_downloadFile->cancelWriting();
            m_downloadFile->deleteLater();
            m_downloadFile = nullptr;
        }
        reply->deleteLater();
        m_downloadActive = false;
        if (ok) {
            m_library->setEpisodeLocalFile(m_activeDownload.feedUrl, m_activeDownload.guid, path);
            emit episodeDownloaded(m_activeDownload.feedUrl, m_activeDownload.guid);
        } else {
            emit episodeDownloadFailed(m_activeDownload.feedUrl, m_activeDownload.guid, error);
        }
        startNextDownload();
    });
}

} // namespace moodify
