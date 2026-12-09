#include "DownloadManager.h"

#include "YtDlp.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace moodify {
namespace {

// Only files inside YtDlp's cache directory are deleted on removal:
// downloaded records may point at the user's own local files there.
bool deleteIfInCache(const QString &localFile)
{
    if (localFile.isEmpty() || !QFile::exists(localFile))
        return false;
    const QString cacheDir = QDir::cleanPath(YtDlp::cacheDir());
    const QString path = QDir::cleanPath(QFileInfo(localFile).absoluteFilePath());
    if (!path.startsWith(cacheDir + QLatin1Char('/'), Qt::CaseInsensitive))
        return false;
    return QFile::remove(path);
}

} // namespace

DownloadManager::DownloadManager(LocalLibrary *library, QObject *parent)
    : QObject(parent)
    , m_library(library ? library : LocalLibrary::instance())
{
    m_fetcher = new YtDlp(this);
    connect(m_fetcher, &YtDlp::audioReady, this, [this](const Track &track, const QString &filePath) {
        const Track stored = track.localFile.isEmpty() && !filePath.isEmpty()
            ? [&] { Track copy = track; copy.localFile = filePath; return copy; }()
            : track;
        m_library->recordDownload(stored, filePath, m_activeJob.playlistId);
        emit downloadsChanged();
        finishOne();
    });
    connect(m_fetcher, &YtDlp::audioFailed, this, [this](const Track &track, const QString &error) {
        emit downloadFailed(track.title, error);
        finishOne();
    });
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
        m_library->recordDownload(track, track.localFile, playlistId);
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
            deleteIfInCache(record.track.localFile);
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
        deleteIfInCache(record.track.localFile);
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
    m_fetcher->fetchAudio(m_activeJob.track, false);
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
