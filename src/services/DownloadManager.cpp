#include "DownloadManager.h"

#include "YtDlp.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace moodify {
namespace {

// Only files inside YtDlp's offline and cache directories are deleted
// on removal: downloaded records may point at the user's own local
// files elsewhere. The cache dir stays listed for records written
// before downloads moved to the offline dir.
bool deleteIfManaged(const QString &localFile)
{
    if (localFile.isEmpty() || !QFile::exists(localFile))
        return false;
    const QString path = QDir::cleanPath(QFileInfo(localFile).absoluteFilePath());
    for (const QString &dirPath : {YtDlp::offlineDir(), YtDlp::cacheDir()}) {
        if (path.startsWith(QDir::cleanPath(dirPath) + QLatin1Char('/'), Qt::CaseInsensitive))
            return QFile::remove(path);
    }
    return false;
}

} // namespace

DownloadManager::DownloadManager(LocalLibrary *library, QObject *parent)
    : QObject(parent)
    , m_library(library ? library : LocalLibrary::instance())
{
    m_fetcher = new YtDlp(this);
    m_fetcher->setOfflineStorage(true);
    migrateCachedDownloads();
    connect(m_fetcher, &YtDlp::audioReady, this, [this](const Track &track, const QString &cachedPath) {
        const QString filePath = YtDlp::moveToOfflineDir(cachedPath);
        m_library->recordDownload(track, filePath, m_activeJob.playlistId);
        emit downloadsChanged();
        finishOne();
    });
    connect(m_fetcher, &YtDlp::audioFailed, this, [this](const Track &track, const QString &error) {
        emit downloadFailed(track.title, error);
        finishOne();
    });
}

void DownloadManager::migrateCachedDownloads()
{
    const QVector<DownloadRecord> records = m_library->downloads();
    for (const DownloadRecord &record : records) {
        const QString moved = YtDlp::moveToOfflineDir(record.track.localFile);
        if (moved != record.track.localFile)
            m_library->recordDownload(record.track, moved, record.playlistId);
    }
}

void DownloadManager::downloadTracks(const QVector<Track> &tracks, int playlistId)
{
    m_completed = 0;
    m_total = 0;
    for (const Track &track : tracks)
        downloadTrack(track, playlistId);
    if (m_total == 0)
        emit progressChanged(0, 0);
}

void DownloadManager::downloadTrack(const Track &track, int playlistId)
{
    if (track.title.trimmed().isEmpty())
        return;
    ++m_total;
    // Already on disk locally: recording it is the whole job.
    if (!track.localFile.isEmpty() && QFile::exists(track.localFile)) {
        m_library->recordDownload(track, YtDlp::moveToOfflineDir(track.localFile), playlistId);
        ++m_completed;
        emit progressChanged(m_completed, m_total);
        emit downloadsChanged();
        return;
    }
    bool queued = m_active && trackKey(m_activeJob.track) == trackKey(track);
    if (!queued) {
        for (const Job &job : m_queue) {
            if (trackKey(job.track) == trackKey(track)) {
                queued = true;
                break;
            }
        }
    }
    if (queued) {
        --m_total;
        return;
    }
    m_queue.enqueue({track, playlistId});
    startNext();
}

bool DownloadManager::removeDownload(const Track &track)
{
    const QVector<DownloadRecord> records = m_library->downloads();
    bool found = false;
    for (const DownloadRecord &record : records) {
        if (trackKey(record.track) == trackKey(track)) {
            found = true;
            deleteIfManaged(record.track.localFile);
            break;
        }
    }
    if (!found)
        found = m_library->isDownloaded(track);
    const bool removed = m_library->removeDownload(track);
    if (removed)
        emit downloadsChanged();
    return removed || found;
}

int DownloadManager::removeDownloads(const QVector<Track> &tracks)
{
    int removed = 0;
    for (const Track &track : tracks) {
        if (removeDownload(track))
            ++removed;
    }
    return removed;
}

bool DownloadManager::removeAllDownloads()
{
    const QVector<DownloadRecord> records = m_library->downloads();
    for (const DownloadRecord &record : records)
        deleteIfManaged(record.track.localFile);
    m_library->removeAllDownloads();
    emit downloadsChanged();
    return !records.isEmpty();
}

void DownloadManager::startNext()
{
    if (m_active || m_queue.isEmpty())
        return;
    m_activeJob = m_queue.dequeue();
    m_active = true;
    m_fetcher->fetchAudio(m_activeJob.track);
}

void DownloadManager::finishOne()
{
    m_active = false;
    ++m_completed;
    emit progressChanged(m_completed, m_total);
    if (m_queue.isEmpty()) {
        emit progressChanged(m_total, m_total);
        return;
    }
    startNext();
}

} // namespace moodify
