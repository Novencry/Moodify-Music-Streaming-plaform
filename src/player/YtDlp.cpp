#include "YtDlp.h"

#include "Player.h"
#include "SpotifyTrackResolver.h"

#ifdef MOODIFY_ARCH_MODULES
#include "ArchModuleManager.h"
#endif

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QMutex>
#include <QPair>
#include <QProcess>
#include <QRegularExpression>
#include <QRunnable>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>



namespace moodify {
namespace {

// One entry per in-flight download, shared across all YtDlp instances
// (resolver/prefetcher/video/backend): a second request for the same
// video joins the running download as a waiter instead of spawning a
// duplicate yt-dlp process writing the same output file.
struct DownloadEntry {
    bool video = false;
    // True when any requester wants the file for actual playback
    // (not just prefetch): the finished download then counts as
    // played for the cache cycle. Waiters OR their flag in.
    bool forPlayback = false;
    QList<QPair<YtDlp *, Track>> audioWaiters;
    QList<QPair<YtDlp *, Track>> videoWaiters;
};
QHash<QString, DownloadEntry> &inFlightDownloads()
{
    static QHash<QString, DownloadEntry> downloads;
    return downloads;
}
QString downloadKey(const QString &videoId, bool video)
{
    return videoId + (video ? QStringLiteral(":video") : QStringLiteral(":audio"));
}

// Spotify-track search result cache: searchQuery -> resolved videoId.
// Lets replay/prefetch skip the second yt-dlp process launch entirely.
QHash<QString, QString> &resolvedVideoIds()
{
    static QHash<QString, QString> ids;
    return ids;
}
void rememberResolvedVideoId(const QString &query, const QString &videoId)
{
    if (query.isEmpty() || videoId.isEmpty())
        return;
    QHash<QString, QString> &ids = resolvedVideoIds();
    if (ids.size() > 1000)
        ids.clear();
    ids.insert(query, videoId);
}

// Cache-cycle "played" set: video ids whose cached file has actually
// been played this session (prefetches do not count). Shared across
// instances like the tables above; guarded because the startup prune
// runs on the pool while notePlayed() runs on the GUI thread.
QSet<QString> &playedCacheIds()
{
    static QSet<QString> ids;
    return ids;
}
QMutex &playedCacheMutex()
{
    static QMutex mutex;
    return mutex;
}
void resetPlayedCacheIds()
{
    const QMutexLocker locker(&playedCacheMutex());
    playedCacheIds().clear();
}

// Retire a still-running process WITHOUT destroying it while running:
// kill() is async, and deleteLater() on a running QProcess logs
// "Destroyed while process is still running" and tears down its
// watcher handles under it (a real crash source under rapid search
// superseding). Disconnect everything, arrange deletion on the
// finished signal (kill guarantees it fires), then kill.
void retireProcess(QProcess *process)
{
    if (!process)
        return;
    process->disconnect();
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
    QObject::connect(process, &QProcess::errorOccurred, process,
                     [process](QProcess::ProcessError error) {
                         if (error == QProcess::FailedToStart)
                             process->deleteLater();
                     });
    process->kill();
}

} // namespace

QString YtDlp::audioFormatForQuality(int qualityIndex)
{
    // Settings → Streaming quality: 0 Automatic, 1 Low, 2 Normal,
    // 3 High, 4 Very High. Each step caps the abr so lower settings
    // really do download smaller/slower streams; the fallbacks keep
    // playback working when a video has nothing in the band.
    switch (qBound(0, qualityIndex, 4)) {
    case 1: // Low — ~64 kbps, data-saver
        return QStringLiteral("bestaudio[abr<=64][ext=m4a]/bestaudio[abr<=64]/bestaudio[abr<=96]/bestaudio/best");
    case 2: // Normal — ~128 kbps
        return QStringLiteral("bestaudio[abr<=128][ext=m4a]/bestaudio[abr<=128]/bestaudio/best");
    case 3: // High — ~192 kbps
        return QStringLiteral("bestaudio[abr<=192][ext=m4a]/bestaudio[abr<=192]/bestaudio[ext=m4a]/bestaudio/best");
    case 4: // Very High — prefer a true high-bitrate m4a where offered
        return QStringLiteral("bestaudio[ext=m4a][abr>=192]/bestaudio[ext=m4a]/bestaudio/best");
    default: // Automatic
        return QStringLiteral("bestaudio[ext=m4a]/bestaudio/best");
    }
}

YtDlp::YtDlp(QObject *parent) : QObject(parent) {
    QDir().mkpath(cacheDir());
    // Prune once per process, off the UI thread: five YtDlp instances
    // are constructed before the first frame, and each used to stat
    // every cache file synchronously in its constructor.
    static std::once_flag pruneOnce;
    std::call_once(pruneOnce, [] {
        QThreadPool::globalInstance()->start([] { pruneCacheImpl(); });
    });
}

void YtDlp::stopAllProcesses() {
    // Search process and the fire-and-forget download processes are all
    // children of this object (see their `new QProcess(this)` sites).
    const QList<QObject *> kids = children();
    for (QObject *kid : kids) {
        auto *process = qobject_cast<QProcess *>(kid);
        if (!process)
            continue;
        retireProcess(process);
    }
    m_searchProcess = nullptr;
    m_streamProcess = nullptr;
    ++m_streamGeneration;
    ++m_spotifyGeneration;
}

QString YtDlp::cacheDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + "/MusicPlayer";
    return base + "/audio";
}

QString YtDlp::offlineDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + "/MusicPlayer";
    return base + "/offline";
}

bool YtDlp::isCacheFile(const QString &path)
{
    if (path.isEmpty())
        return false;
    const QString dir = QDir::cleanPath(cacheDir());
    const QString file = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    return file.startsWith(dir + QLatin1Char('/'), Qt::CaseInsensitive);
}

QString YtDlp::moveToOfflineDir(const QString &path)
{
    if (!isCacheFile(path) || !QFile::exists(path))
        return path;
    QDir().mkpath(offlineDir());
    const QString target = offlineDir() + QLatin1Char('/') + QFileInfo(path).fileName();
    if (QFile::exists(target))
        return target;
    if (QFile::rename(path, target) || QFile::copy(path, target))
        return target;
    return path;
}

qint64 YtDlp::cacheSizeBytes()
{
    qint64 total = 0;
    const QFileInfoList entries = QDir(cacheDir()).entryInfoList(QDir::Files);
    for (const QFileInfo &info : entries)
        total += info.size();
    return total;
}

int YtDlp::clearCache()
{
    int removed = 0;
    const QFileInfoList entries = QDir(cacheDir()).entryInfoList(QDir::Files);
    for (const QFileInfo &info : entries) {
        if (QFile::remove(info.absoluteFilePath()))
            ++removed;
    }
    return removed;
}

void YtDlp::pruneCache() {
    // Debounced wrapper for the per-download call site: at most one
    // full directory scan per two minutes (the startup scan runs once
    // via the constructor's call_once).
    static std::atomic<qint64> lastPruneMs{0};
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    qint64 last = lastPruneMs.load();
    if (nowMs - last < 120000)
        return;
    if (!lastPruneMs.compare_exchange_strong(last, nowMs))
        return;
    pruneCacheImpl();
}

void YtDlp::pruneCacheImpl() {
    // The download cache otherwise grows without bound: every played or
    // prefetched track (audio and video) lands here permanently. It is
    // a cycle with an 800 MiB hard cap: once the cache grows past the
    // cap the whole cache is cleared and refilling starts over (the
    // same restart happens when every cached song has been played —
    // see notePlayed()). Files locked by a playing track survive the
    // clear (the OS refuses the removal) and simply start the new
    // cycle as its first entries. Called at construction (startup,
    // when nothing is downloading) and before each new download, so a
    // long session cannot exceed the cap by more than the downloads
    // already in flight.
    QFileInfoList entries = QDir(cacheDir()).entryInfoList(QDir::Files);
    qint64 total = 0;
    for (const QFileInfo &info : std::as_const(entries))
        total += info.size();
    if (total <= kMaxCacheBytes)
        return;

    const int removedCount = clearCache();
    resetPlayedCacheIds();
    qInfo() << "YtDlp cache cycle: cleared" << removedCount << "files ("
            << (total / (1024 * 1024)) << "MiB over the "
            << (kMaxCacheBytes / (1024 * 1024)) << "MiB cap); refilling";
}

QString YtDlp::cacheIdForFileName(const QString &fileName)
{
    const int dot = fileName.indexOf(QLatin1Char('.'));
    return dot > 0 ? fileName.left(dot) : fileName;
}

bool YtDlp::allCacheFilesPlayed(const QStringList &fileNames,
                                const QStringList &playedIds)
{
    if (fileNames.isEmpty())
        return false;
    const QSet<QString> played(playedIds.cbegin(), playedIds.cend());
    for (const QString &fileName : fileNames) {
        if (!played.contains(cacheIdForFileName(fileName)))
            return false;
    }
    return true;
}

void YtDlp::notePlayed(const QString &videoId)
{
    if (videoId.isEmpty() || !QCoreApplication::instance())
        return;
    {
        const QMutexLocker locker(&playedCacheMutex());
        playedCacheIds().insert(videoId);
    }
    m_lastPlayedId = videoId;
    // Defer the clear-all evaluation one event-loop turn: callers
    // reach us from the cache-hit/download-finish path right before
    // emitting audioReady, and the player opens the file from that
    // signal — clearing synchronously here could delete the file it
    // is about to open. One turn later playback has it locked (and
    // locked files survive a clear anyway).
    QTimer::singleShot(0, this, [this, videoId] {
        QStringList fileNames;
        QStringList played;
        {
            const QMutexLocker locker(&playedCacheMutex());
            played = playedCacheIds().values();
        }
        const QFileInfoList entries = QDir(cacheDir()).entryInfoList(QDir::Files);
        fileNames.reserve(entries.size());
        for (const QFileInfo &info : entries)
            fileNames.append(info.fileName());
        if (!allCacheFilesPlayed(fileNames, played))
            return;
        // Keep the just-played file: QMediaPlayer opens it asynchronously,
        // so one event-loop turn later it may still not hold the file
        // open — deleting it here made first-ever playback fail with
        // "No such file or directory" on a fresh (single-file) cache.
        // It simply starts the new cycle as its first entry.
        int removed = 0;
        for (const QFileInfo &info : entries) {
            const QString id = cacheIdForFileName(info.fileName());
            if (id == videoId || id == m_lastPlayedId)
                continue;
            if (QFile::remove(info.absoluteFilePath()))
                ++removed;
        }
        resetPlayedCacheIds();
        qInfo() << "YtDlp cache cycle: every cached song has been played;"
                << "cleared" << removed << "files and restarted the cache";
    });
}

QString YtDlp::findExecutable() {
    static QString cached;
    if (!cached.isEmpty())
        return cached;

    const QString fromEnv = qEnvironmentVariable("YTDLP_PATH");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv))
        return cached = fromEnv;

    // Updater-managed pinned copy (MoodifyUpdater downloads it there
    // only when no usable copy exists anywhere). Wins over PATH so the
    // shipped yt-dlp version is the one playback is tested with.
    const QString managedTools =
        qEnvironmentVariable("LOCALAPPDATA") + "/Moodify/tools/yt-dlp.exe";
    if (QFileInfo::exists(managedTools))
        return cached = managedTools;

    const QString onPath = QStandardPaths::findExecutable("yt-dlp");
    if (!onPath.isEmpty())
        return cached = onPath;

    const QStringList candidates = {
        qEnvironmentVariable("LOCALAPPDATA") + "/Microsoft/WinGet/Links/yt-dlp.exe",
        qEnvironmentVariable("USERPROFILE") + "/scoop/shims/yt-dlp.exe",
        QStringLiteral("C:/ProgramData/chocolatey/bin/yt-dlp.exe"),
        QCoreApplication::applicationDirPath() + "/yt-dlp.exe",
    };
    for (const QString &candidate : candidates) {
        if (QFileInfo::exists(candidate))
            return cached = candidate;
    }



    QDir packagesDir(qEnvironmentVariable("LOCALAPPDATA") + "/Microsoft/WinGet/Packages");
    const QStringList packageDirs = packagesDir.entryList({"yt-dlp.yt-dlp_*"}, QDir::Dirs);
    for (const QString &dirName : packageDirs) {
        const QString candidate = packagesDir.absoluteFilePath(dirName + "/yt-dlp.exe");
        if (QFileInfo::exists(candidate))
            return cached = candidate;
    }

    return {};
}

QString YtDlp::executable() {
    static bool logged = false;
    const QString result = findExecutable();
    if (!logged && !result.isEmpty()) {
        logged = true;
        qInfo() << "Using yt-dlp executable:" << result;
    }
    return result;
}

QString YtDlp::findVideoFile(const QString &id) {
    if (id.isEmpty())
        return {};
    // Only ".video.avc." files are usable: they are the H.264 downloads
    // (see the format selector in downloadVideo). Legacy ".video."
    // files are AV1-in-MP4, which the Windows Media Foundation backend
    // cannot decode (black screen / no playback), so they are deleted
    // instead of being served from cache again.
    const QString candidate =
        cacheDir() + QLatin1Char('/') + id + QStringLiteral(".video.avc.mp4");
    if (QFileInfo::exists(candidate))
        return candidate;
    const QString legacy = cacheDir() + QLatin1Char('/') + id + QStringLiteral(".video.mp4");
    if (QFileInfo::exists(legacy))
        QFile::remove(legacy);
    return {};
}

int YtDlp::qualityTier(int qualityIndex)
{
    const int index = qBound(0, qualityIndex, 4);
    return index == 0 ? adaptiveTierForBandwidth(measuredBandwidthBps()) : index;
}

namespace {

std::atomic<double> g_bandwidthBps{0.0};

void noteDownloadSpeed(double bytesPerSec)
{
    if (bytesPerSec <= 0)
        return;
    double current = g_bandwidthBps.load();
    const double next = current <= 0 ? bytesPerSec : current * 0.65 + bytesPerSec * 0.35;
    g_bandwidthBps.store(next);
}

} // namespace

int YtDlp::adaptiveTierForBandwidth(double bytesPerSec)
{
    if (bytesPerSec <= 0)
        return 3; // unmeasured: High is a sane first download
    if (bytesPerSec < 700 * 1024)
        return 1;
    if (bytesPerSec < 2.5 * 1024 * 1024)
        return 2;
    if (bytesPerSec < 6.0 * 1024 * 1024)
        return 3;
    return 4;
}

double YtDlp::measuredBandwidthBps()
{
    return g_bandwidthBps.load();
}

QString YtDlp::audioFileTag(int tier)
{
    return QStringLiteral("q%1").arg(qBound(1, tier, 4));
}

QString YtDlp::pickCachedAudio(const QStringList &fileNames, const QString &id, int minTier)
{
    // Partial downloads and the per-format/video leftovers yt-dlp leaves
    // next to the merged file (id.f251.webm, id.video.avc.mp4) never count.
    static const QRegularExpression leftover(QStringLiteral(R"(^(video|f\d+(-\w+)?)\.)"));
    static const QRegularExpression tagged(QStringLiteral(R"(^q([1-4])\.(.+)$)"));
    QString best;
    int bestTier = 0;
    QString untagged;
    for (const QString &name : fileNames) {
        if (!name.startsWith(id + QLatin1Char('.')))
            continue;
        if (name.endsWith(QStringLiteral(".part"), Qt::CaseInsensitive)
            || name.endsWith(QStringLiteral(".ytdl"), Qt::CaseInsensitive))
            continue;
        const QString rest = name.mid(id.size() + 1);
        if (leftover.match(rest).hasMatch())
            continue;
        const QRegularExpressionMatch tag = tagged.match(rest);
        if (!tag.hasMatch()) {
            if (untagged.isEmpty())
                untagged = name;
            continue;
        }
        if (leftover.match(tag.captured(2)).hasMatch())
            continue;
        const int tier = tag.captured(1).toInt();
        if (tier >= minTier && tier > bestTier) {
            best = name;
            bestTier = tier;
        }
    }
    return best.isEmpty() ? untagged : best;
}

QString YtDlp::findCachedFile(const QString &id, int minTier) {
    if (id.isEmpty())
        return {};
    for (const QString &dirPath : {offlineDir(), cacheDir()}) {
        const QDir dir(dirPath);
        const QString name = pickCachedAudio(
            dir.entryList({id + QStringLiteral(".*")}, QDir::Files), id, minTier);
        if (!name.isEmpty())
            return dir.absoluteFilePath(name);
    }
    return {};
}

void YtDlp::removeLowerTierAudio(const QString &id, int tier, const QString &dirPath) {
    // A file the player still has open survives (the OS refuses the
    // removal); the cache cycle clears it later.
    QDir dir(dirPath);
    for (int lower = 1; lower < tier; ++lower) {
        const QString prefix = id + QLatin1Char('.') + audioFileTag(lower) + QLatin1Char('.');
        for (const QString &name : dir.entryList({prefix + QLatin1Char('*')}, QDir::Files))
            dir.remove(name);
    }
}

void YtDlp::cancelSearch() {
    ++m_searchGeneration;
    if (m_searchProcess) {
        retireProcess(m_searchProcess);
        m_searchProcess = nullptr;
    }
}

void YtDlp::search(const QString &query, int maxResults) {
    // An empty search is a cancellation, not a search: never spawn a
    // yt-dlp for blank text, and never emit a stale result for it.
    if (query.trimmed().isEmpty()) {
        cancelSearch();
        return;
    }

    const QString exe = executable();
    if (exe.isEmpty()) {
        emit searchFailed(tr("yt-dlp was not found. Install it (winget install yt-dlp.yt-dlp) "
                             "or set the YTDLP_PATH environment variable."));
        return;
    }

    const quint64 generation = ++m_searchGeneration;
    if (m_searchProcess) {
        retireProcess(m_searchProcess);
        m_searchProcess = nullptr;
    }

    auto *process = new QProcess(this);
    m_searchProcess = process;

    // Settled-once guard: errorOccurred(FailedToStart) and finished
    // must not both run (and both deleteLater the same captured
    // process) — the first one disconnects us and owns the deletion.
    auto settled = std::make_shared<bool>(false);
    connect(process, &QProcess::errorOccurred, this,
            [this, process, generation, settled](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart && !*settled) {
                    *settled = true;
                    if (generation == m_searchGeneration) {
                        if (m_searchProcess == process)
                            m_searchProcess = nullptr;
                        emit searchFailed(
                            tr("Could not start yt-dlp: %1").arg(process->errorString()));
                    }
                    process->disconnect(this);
                    process->deleteLater();
                }
            });

    connect(process, &QProcess::finished, this,
            [this, process, generation, settled](int code, QProcess::ExitStatus status) {
                if (*settled)
                    return;
                *settled = true;
                const QByteArray out = process->readAllStandardOutput();
                const QByteArray err = process->readAllStandardError();
                if (m_searchProcess == process)
                    m_searchProcess = nullptr;
                process->disconnect(this);
                process->deleteLater();

                if (generation != m_searchGeneration)
                    return; // superseded/cancelled while yt-dlp was running

                if (status != QProcess::NormalExit || code != 0) {
                    emit searchFailed(tr("YouTube search failed: %1")
                                          .arg(QString::fromUtf8(err).trimmed().right(400)));
                    return;
                }
                // Parse on the thread pool: a `--dump-single-json`
                // payload (thumbnails and all, up to 60 entries) is
                // the heaviest JSON parse in the app, and doing it on
                // the GUI thread froze typing for its whole duration.
                // The generation is re-checked on the GUI thread
                // before emitting, so a search superseded while its
                // parse was queued can never deliver stale results.
                QThreadPool::globalInstance()->start([this, generation, out] {
                    QVector<Track> tracks;
                    QString error;
                    const bool ok = parseSearchJson(out, tracks, error);
                    QMetaObject::invokeMethod(
                        this,
                        [this, generation, ok, error, tracks] {
                            if (generation != m_searchGeneration)
                                return;
                            if (!ok) {
                                emit searchFailed(
                                    tr("Unexpected output from yt-dlp: %1").arg(error));
                            } else {
                                emit searchFinished(tracks);
                            }
                        },
                        Qt::QueuedConnection);
                });
            });

    process->start(exe, {"--flat-playlist", "--dump-single-json", "--no-warnings",
                         QStringLiteral("ytsearch%1:%2").arg(maxResults).arg(query)});
    // A hung search must not hold the QProcess (and m_searchProcess) forever.
    QTimer::singleShot(60000, process, [process] {
        if (process->state() == QProcess::Running)
            process->kill();
    });
    // Autoplay's search runs with the window tray-hidden/unfocused:
    // keep the child out of EcoQoS throttling or the search crawls.
    disablePowerThrottlingForProcess(process->processId());
}

bool YtDlp::parseSearchJson(const QByteArray &json, QVector<Track> &tracks, QString &error) {
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (doc.isNull() || !doc.isObject()) {
        error = parseError.errorString();
        tracks.clear();
        return false;
    }

    const QJsonArray entries = doc.object().value("entries").toArray();
    tracks.clear();
    tracks.reserve(entries.size());

    // thread_local: this parser runs on thread-pool workers (several
    // YtDlp instances parse in parallel), so each thread compiles and
    // uses its own copy instead of sharing one regex across threads.
    static thread_local const QRegularExpression topicSuffix("\\s*-\\s*Topic$");
    for (const QJsonValue &value : entries) {
        const QJsonObject object = value.toObject();
        const QString id = object.value("id").toString();
        if (id.isEmpty())
            continue;

        Track track;
        track.source = TrackSource::YouTube;
        track.id = id;
        track.title = object.value("title").toString();
        track.artist = object.value("uploader").toString().remove(topicSuffix);
        if (track.artist.isEmpty())
            track.artist = object.value("channel").toString().remove(topicSuffix);
        track.durationSec = int(object.value("duration").toDouble());

        const QJsonArray thumbnails = object.value("thumbnails").toArray();
        for (const QJsonValue &thumb : thumbnails) {
            const QString url = thumb.toObject().value("url").toString();
            if (url.contains(QStringLiteral("hqdefault"))) {
                track.artworkUrl = url;
                break;
            }
        }
        if (track.artworkUrl.isEmpty() && !thumbnails.isEmpty())
            track.artworkUrl = thumbnails.last().toObject().value("url").toString();
        if (track.artworkUrl.isEmpty())
            track.artworkUrl = object.value("thumbnail").toString();
        if (track.artworkUrl.isEmpty())
            track.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/mqdefault.jpg").arg(id);

        tracks.push_back(track);
    }

    error.clear();
    return true;
}

namespace {

const QRegularExpression &variantKeyword()
{
    static const QRegularExpression keyword(
        QStringLiteral(R"(\b(live|remix|acoustic|cover|karaoke|instrumental|nightcore|sped\s*up|slowed(?:\s*\+\s*reverb)?|reverb|lo-?fi|8d)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    return keyword;
}





QString variantSuffixForTitle(const QString &matchedTitle, const QString &originalTitle)
{
    static const QRegularExpression bracketed(QStringLiteral(R"([\[(]([^\])]{1,60})[\])])"));
    QStringList suffixes;
    auto match = bracketed.globalMatch(matchedTitle);
    while (match.hasNext()) {
        const QString segment = match.next().captured(1).trimmed();
        if (variantKeyword().match(segment).hasMatch()
            && !originalTitle.contains(segment, Qt::CaseInsensitive)
            && !suffixes.contains(segment, Qt::CaseInsensitive))
            suffixes.append(segment);
    }
    if (suffixes.isEmpty()) {
        const auto keywordMatch = variantKeyword().match(matchedTitle);
        if (keywordMatch.hasMatch() && !variantKeyword().match(originalTitle).hasMatch())
            suffixes.append(keywordMatch.captured(1).trimmed());
    }
    return suffixes.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(suffixes.join(QStringLiteral(") (")));
}

}

int YtDlp::pickSearchMatch(const QVector<YtSearchCandidate> &candidates, int expectedDurationSec) {
    if (expectedDurationSec <= 0)
        return candidates.isEmpty() ? -1 : 0;

    const double tolerance = qMax(15.0, expectedDurationSec * 0.10);
    int unmeasured = -1;
    for (int i = 0; i < candidates.size(); ++i) {
        const double duration = candidates.at(i).durationSec;
        if (duration <= 0) {
            if (unmeasured < 0)
                unmeasured = i;
            continue;
        }
        if (qAbs(duration - expectedDurationSec) <= tolerance)
            return i;
    }
    return unmeasured;
}

namespace {

// Lowercased words of `text` outside (...) and [...], letters and digits only.
QStringList titleWords(const QString &text)
{
    QString plain;
    int depth = 0;
    for (const QChar ch : text) {
        if (ch == QLatin1Char('(') || ch == QLatin1Char('['))
            ++depth;
        else if (ch == QLatin1Char(')') || ch == QLatin1Char(']'))
            depth = qMax(0, depth - 1);
        else if (depth == 0)
            plain.append(ch.isLetterOrNumber() ? ch.toLower() : QChar(QLatin1Char(' ')));
    }
    return plain.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

}

QStringList YtDlp::fallbackSearchQueries(const Track &track)
{
    const QStringList words = titleWords(track.title);
    if (words.isEmpty())
        return {};
    const QString artist = track.artist.trimmed();
    const auto join = [&artist](const QStringList &parts) {
        return (artist + QLatin1Char(' ') + parts.join(QLatin1Char(' '))).trimmed();
    };

    QStringList queries;
    if (words.size() >= 2) {
        for (int skip = 0; skip < qMin(int(words.size()), 3); ++skip) {
            QStringList rest = words;
            rest.removeAt(skip);
            queries.append(join(rest));
        }
    }
    if (track.year > 0)
        queries.append(join(words) + QLatin1Char(' ') + QString::number(track.year));
    queries.removeDuplicates();
    return queries;
}

QVector<YtSearchCandidate> YtDlp::withTitleWords(const QVector<YtSearchCandidate> &candidates,
                                                 const QString &title)
{
    const QStringList wanted = titleWords(title);
    QVector<YtSearchCandidate> kept;
    for (const YtSearchCandidate &candidate : candidates) {
        const QStringList have = titleWords(candidate.title);
        const bool all = std::all_of(wanted.begin(), wanted.end(),
                                     [&have](const QString &word) { return have.contains(word); });
        if (all)
            kept.append(candidate);
    }
    return kept;
}

void YtDlp::fetchAudio(const Track &track, bool prefetch) {
    const QString exe = executable();
    if (exe.isEmpty()) {
        emit audioFailed(track, tr("yt-dlp was not found. Install it or set YTDLP_PATH."));
        return;
    }

    if (track.source == TrackSource::Spotify) {
        resolveSpotifyAudio(track, prefetch);
        return;
    }

    downloadVideo(track, track.id, false, !prefetch);
}

void YtDlp::fetchAudioStreamFirst(const Track &track)
{
    m_streamNext = true;
    m_nextDownloadOnly = false;
    fetchAudio(track, false);
}

void YtDlp::fetchAudioDownloadOnly(const Track &track)
{
    m_nextDownloadOnly = true;
    m_streamNext = false;
    fetchAudio(track, false);
}

bool YtDlp::streamFirstEnabled()
{
    return QSettings().value(QStringLiteral("moodify/settings/streamFirst"), true).toBool();
}

bool YtDlp::opportunisticCacheEnabled()
{
    return QSettings().value(QStringLiteral("moodify/settings/opportunisticCache"), true).toBool();
}

QString YtDlp::parseStreamUrl(const QByteArray &output)
{
    const QStringList lines = QString::fromUtf8(output).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
            || trimmed.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
            return trimmed;
    }
    return QString();
}

bool YtDlp::tryArchStream(const Track &track)
{
#ifdef MOODIFY_ARCH_MODULES
    if (!m_archModules)
        return false;
    // Android provider chain: module search by title/artist, then the
    // module's own stream URL for its best candidate. Duration-shaped
    // sanity is the module's job; a returned URL plays like any stream.
    const QVector<Track> candidates = m_archModules->searchTracks(track.searchQuery());
    for (const Track &candidate : candidates) {
        const QString url = m_archModules->getTrackStreamUrl(candidate);
        if (url.isEmpty())
            continue;
        Track ready = track;
        if (!candidate.id.isEmpty())
            ready.id = candidate.id;
        if (!candidate.title.isEmpty())
            ready.title = candidate.title;
        if (!candidate.artist.isEmpty())
            ready.artist = candidate.artist;
        if (!candidate.artworkUrl.isEmpty() && ready.artworkUrl.isEmpty())
            ready.artworkUrl = candidate.artworkUrl;
        emit streamReady(ready, url);
        return true;
    }
#else
    Q_UNUSED(track);
#endif
    return false;
}

void YtDlp::resolveStreamFirst(const Track &track, const QString &videoId, int effectiveQuality,
                               int tier, const QString &spotifyId)
{
    Q_UNUSED(tier);
    retireProcess(m_streamProcess);
    const quint64 generation = ++m_streamGeneration;
    auto *process = new QProcess(this);
    m_streamProcess = process;
    auto settled = std::make_shared<bool>(false);
    auto fallback = [this, track, videoId, spotifyId, settled, generation]() {
        if (*settled || generation != m_streamGeneration)
            return;
        *settled = true;
        downloadVideo(track, videoId, false, true, spotifyId);
    };
    connect(process, &QProcess::errorOccurred, this,
            [this, process, fallback](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart) {
                    if (m_streamProcess == process)
                        m_streamProcess = nullptr;
                    process->deleteLater();
                    fallback();
                }
            });
    connect(process, &QProcess::finished, this,
            [this, process, track, videoId, spotifyId, settled, generation](int code,
                                                                             QProcess::ExitStatus status) {
                if (*settled || generation != m_streamGeneration)
                    return;
                *settled = true;
                const QByteArray out = process->readAllStandardOutput();
                if (m_streamProcess == process)
                    m_streamProcess = nullptr;
                process->deleteLater();
                const QString url =
                    (status == QProcess::NormalExit && code == 0) ? parseStreamUrl(out) : QString();
                if (url.isEmpty()) {
                    downloadVideo(track, videoId, false, true, spotifyId);
                    return;
                }
                Track ready = track;
                ready.id = videoId;
                ready.source = TrackSource::YouTube;
                emit streamReady(ready, url);
                notePlayed(videoId);
            });
    emit audioProgress(tr("Streaming \"%1\"…").arg(track.title));
    process->start(executable(),
                   {QStringLiteral("-g"), QStringLiteral("-f"), audioFormatForQuality(effectiveQuality),
                    QStringLiteral("--no-warnings"), QStringLiteral("--no-playlist"),
                    QStringLiteral("https://www.youtube.com/watch?v=%1").arg(videoId)});
    QTimer::singleShot(30000, process, [this, process, fallback, settled, generation] {
        if (*settled || generation != m_streamGeneration)
            return;
        if (m_streamProcess == process)
            m_streamProcess = nullptr;
        retireProcess(process);
        fallback();
    });
    disablePowerThrottlingForProcess(process->processId());
}

void YtDlp::resolveSpotifyAudio(const Track &track, bool prefetch) {
    // Replay/prefetch of a track resolved earlier in this session:
    // go straight to the download (which itself hits the file cache
    // when present) instead of paying for a second lookup.
    if (const QString cachedId = resolvedVideoIds().value(track.searchQuery());
        !cachedId.isEmpty() && !SpotifyTrackResolver::rejectedIds(track.id).contains(cachedId)) {
        startDownload(track, cachedId, QString(), QString(), !prefetch);
        return;
    }

    const QString spotifyId = track.id;
    if (!SpotifyTrackResolver::isTrackId(spotifyId)) {
        searchYouTube(track, track.searchQuery(), track.durationSec, prefetch, {});
        return;
    }

    const SpotifyTrackResolver::Match cached = SpotifyTrackResolver::cachedMatch(spotifyId, track.durationSec);
    if (!cached.videoId.isEmpty()) {
        startDownload(track, cached.videoId, cached.videoTitle, spotifyId, !prefetch);
        return;
    }

    if (!m_spotify)
        m_spotify = new SpotifyTrackResolver(this);
    emit audioProgress(tr("Reading the Spotify page for \"%1\"…").arg(track.searchQuery()));
    const quint64 generation = m_spotifyGeneration;
    m_spotify->fetchMeta(spotifyId, this,
                         [this, track, prefetch, spotifyId, generation](const SpotifyTrackMeta &meta) {
        if (generation != m_spotifyGeneration)
            return;
        if (!meta.isValid()) {
            searchYouTube(track, track.searchQuery(), track.durationSec, prefetch, {});
            return;
        }
        const int expected = track.durationSec > 0 ? track.durationSec : meta.durationSec;
        searchYouTube(track, SpotifyTrackResolver::searchQuery(meta), expected, prefetch, spotifyId);
    });
}

void YtDlp::searchYouTube(const Track &track, const QString &query, int expectedDurationSec,
                          bool prefetch, const QString &rememberAs, QStringList fallbacks,
                          bool isFallback) {
    emit audioProgress(tr("Finding a YouTube match for \"%1\"…").arg(track.searchQuery()));
    auto *process = new QProcess(this);
    auto settled = std::make_shared<bool>(false);
    connect(process, &QProcess::errorOccurred, this,
            [this, process, track, settled](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart && !*settled) {
                    *settled = true;
                    process->deleteLater();
                    emit audioFailed(track, tr("Could not start yt-dlp: %1")
                                                .arg(process->errorString()));
                }
            });
    connect(process, &QProcess::finished, this,
            [this, process, track, prefetch, expectedDurationSec, rememberAs, settled, fallbacks,
             isFallback](int code, QProcess::ExitStatus status) mutable {
                if (*settled)
                    return;
                *settled = true;
                const QByteArray out = process->readAllStandardOutput();
                const QByteArray err = process->readAllStandardError();
                process->deleteLater();

                if (status != QProcess::NormalExit || code != 0) {
                    emit audioFailed(track, tr("YouTube match failed: %1")
                                                .arg(QString::fromUtf8(err).trimmed().right(300)));
                    return;
                }

                const QJsonArray entries = QJsonDocument::fromJson(out)
                                               .object()
                                               .value("entries")
                                               .toArray();
                QVector<YtSearchCandidate> candidates;
                for (const QJsonValue &entry : entries) {
                    const QJsonObject object = entry.toObject();
                    const QString id = object.value("id").toString();
                    if (id.isEmpty())
                        continue;
                    candidates.append({id, object.value("title").toString(),
                                       object.value("duration").toDouble()});
                }
                if (!rememberAs.isEmpty()) {
                    candidates = SpotifyTrackResolver::withoutRejected(
                        candidates, SpotifyTrackResolver::rejectedIds(rememberAs));
                }
                if (isFallback)
                    candidates = withTitleWords(candidates, track.title);
                if (candidates.isEmpty()) {
                    if (!isFallback)
                        fallbacks = fallbackSearchQueries(track);
                    if (!fallbacks.isEmpty()) {
                        const QString next = fallbacks.takeFirst();
                        qInfo() << "YouTube search found nothing for" << track.searchQuery()
                                << "- retrying as" << next;
                        searchYouTube(track, next, expectedDurationSec, prefetch, rememberAs,
                                      fallbacks, true);
                        return;
                    }
                    emit audioFailed(track, tr("No YouTube match found for \"%1\".")
                                                .arg(track.searchQuery()));
                    return;
                }

                const int picked = pickSearchMatch(candidates, expectedDurationSec);
                if (picked < 0) {
                    emit audioFailed(track, tr("No YouTube result matches the length of \"%1\".")
                                                .arg(track.searchQuery()));
                    return;
                }
                const YtSearchCandidate &match = candidates.at(picked);
                const QString videoId = match.videoId;

                if (prefetch) {
                    const double matchDuration = match.durationSec;
                    const bool muchLongerThanSong = expectedDurationSec <= 0
                        || matchDuration > expectedDurationSec * 2.0 + 120;
                    if (matchDuration > 1200 && muchLongerThanSong) {
                        emit audioFailed(track, tr("Prefetch skipped \"%1\": matched video "
                                                   "is much longer than the song.")
                                                  .arg(track.searchQuery()));
                        return;
                    }
                }

                const QString videoTitle = match.title;
                rememberResolvedVideoId(track.searchQuery(), videoId);
                if (!rememberAs.isEmpty())
                    SpotifyTrackResolver::rememberMatch(
                        rememberAs, {videoId, videoTitle, int(match.durationSec)});
                startDownload(track, videoId, videoTitle, rememberAs, !prefetch);
            });

    const int rejected =
        rememberAs.isEmpty() ? 0 : int(SpotifyTrackResolver::rejectedIds(rememberAs).size());
    process->start(executable(), {"--flat-playlist", "--dump-single-json", "--no-warnings",
                                  QStringLiteral("ytsearch%1:%2")
                                      .arg((isFallback ? 8 : 3) + rejected)
                                      .arg(query)});
    QTimer::singleShot(60000, process, [process] {
        if (process->state() == QProcess::Running)
            process->kill();
    });
    disablePowerThrottlingForProcess(process->processId());
}

void YtDlp::startDownload(const Track &track, const QString &videoId, const QString &videoTitle,
                          const QString &spotifyId, bool forPlayback) {
    Track resolved = track;
    resolved.id = videoId;
    resolved.source = TrackSource::YouTube;

    resolved.title = track.title + variantSuffixForTitle(videoTitle, track.title);
    if (resolved.artworkUrl.isEmpty())
        resolved.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/mqdefault.jpg").arg(videoId);

    emit audioProgress(tr("Downloading \"%1\"…").arg(resolved.title));
    downloadVideo(resolved, videoId, false, forPlayback, spotifyId);
}

void YtDlp::fetchVideo(const Track &track) {
    const QString exe = executable();
    if (exe.isEmpty()) {
        emit videoFailed(track, tr("yt-dlp was not found. Install it or set YTDLP_PATH."));
        return;
    }

    if (track.source == TrackSource::Spotify) {
        if (const QString cachedId = resolvedVideoIds().value(track.searchQuery());
            !cachedId.isEmpty()) {
            Track resolved = track;
            resolved.id = cachedId;
            resolved.source = TrackSource::YouTube;
            if (resolved.artworkUrl.isEmpty())
                resolved.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(cachedId);
            emit audioProgress(tr("Downloading music video \"%1\"…").arg(resolved.title));
            downloadVideo(resolved, cachedId, true, true);
            return;
        }

        emit audioProgress(tr("Finding the music video for \"%1\"…").arg(track.searchQuery()));
        auto *process = new QProcess(this);
        auto settled = std::make_shared<bool>(false);
        connect(process, &QProcess::errorOccurred, this,
                [this, process, track, settled](QProcess::ProcessError error) {
                    if (error == QProcess::FailedToStart && !*settled) {
                        *settled = true;
                        process->deleteLater();
                        emit videoFailed(track, tr("Could not start yt-dlp: %1")
                                                    .arg(process->errorString()));
                    }
                });
        connect(process, &QProcess::finished, this,
                [this, process, track, settled](int code, QProcess::ExitStatus status) {
                    if (*settled)
                        return;
                    *settled = true;
                    const QByteArray out = process->readAllStandardOutput();
                    const QByteArray err = process->readAllStandardError();
                    process->deleteLater();

                    if (status != QProcess::NormalExit || code != 0) {
                        emit videoFailed(track, tr("Music video match failed: %1")
                                                    .arg(QString::fromUtf8(err).trimmed().right(300)));
                        return;
                    }

                    const QJsonArray entries = QJsonDocument::fromJson(out)
                                                   .object()
                                                   .value("entries")
                                                   .toArray();
                    if (entries.isEmpty()) {
                        emit videoFailed(track, tr("No music video found for \"%1\".")
                                                    .arg(track.searchQuery()));
                        return;
                    }

                    const QJsonObject match = entries.first().toObject();
                    const QString videoId = match.value("id").toString();
                    if (videoId.isEmpty()) {
                        emit videoFailed(track, tr("No playable music video found."));
                        return;
                    }

                    rememberResolvedVideoId(track.searchQuery(), videoId);

                    Track resolved = track;
                    resolved.id = videoId;
                    resolved.source = TrackSource::YouTube;
                    resolved.title = track.title
                        + variantSuffixForTitle(match.value("title").toString(), track.title);
                    if (resolved.artworkUrl.isEmpty())
                        resolved.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(videoId);

                    emit audioProgress(tr("Downloading music video \"%1\"…").arg(resolved.title));
                    downloadVideo(resolved, videoId, true, true);
                });

        process->start(exe, {"--flat-playlist", "--dump-single-json", "--no-warnings",
                             QStringLiteral("ytsearch1:%1 official music video").arg(track.searchQuery())});
        QTimer::singleShot(60000, process, [process] {
            if (process->state() == QProcess::Running)
                process->kill();
        });
        disablePowerThrottlingForProcess(process->processId());
        return;
    }

    downloadVideo(track, track.id, true, true);
}

void YtDlp::downloadVideo(const Track &track, const QString &videoId, bool video,
                          bool forPlayback, const QString &spotifyId) {
    // Settings → Streaming quality, read live so a change applies to the
    // next song without a restart.
    const int quality =
        QSettings().value(QStringLiteral("moodify/settings/streamingQuality"), 4).toInt();
    // Automatic quality adapts to measured bandwidth (see qualityTier).
    const int effectiveQuality =
        quality == 0 ? adaptiveTierForBandwidth(measuredBandwidthBps()) : quality;
    const int tier = qualityTier(effectiveQuality);
    const bool offline = m_offlineStorage && !video;
    if (offline)
        forPlayback = false;
    // One-shot playback-mode flags (stream-first / download-only): take
    // them now so a cache hit or a fallback cannot leak them into the
    // next request on this instance.
    const bool streamWanted = m_streamNext && !m_nextDownloadOnly;
    const bool downloadOnly = m_nextDownloadOnly;
    m_streamNext = false;
    m_nextDownloadOnly = false;
    const QString cached = video ? findVideoFile(videoId) : findCachedFile(videoId, tier);
    if (!cached.isEmpty()) {
        if (forPlayback)
            notePlayed(videoId);
        Track ready = track;
        ready.localFile = cached;
        if (video)
            emit videoReady(ready, cached);
        else
            emit audioReady(ready, cached);
        return;
    }

    // Join an identical download already in flight (possibly started by
    // the prefetcher or video resolver instance) instead of spawning a
    // second yt-dlp writing the same output file.
    const QString key = downloadKey(videoId, video);
    if (auto it = inFlightDownloads().find(key); it != inFlightDownloads().end()) {
        if (forPlayback)
            it->forPlayback = true;
        (video ? it->videoWaiters : it->audioWaiters).append(qMakePair(this, track));
        return;
    }

    // Hybrid provider chain (Android method): cache -> .arch provider
    // stream -> yt-dlp progressive stream -> full download. Playback
    // requests only — prefetch and explicit downloads go straight to
    // the resumable downloader.
    if (!video && forPlayback && streamWanted && !downloadOnly && tryArchStream(track)) {
        return;
    }
    if (!video && forPlayback && streamWanted && !downloadOnly && streamFirstEnabled()) {
        resolveStreamFirst(track, videoId, effectiveQuality, tier, spotifyId);
        return;
    }

    const QString outDir = offline ? offlineDir() : cacheDir();
    QDir().mkpath(outDir);
    if (!offline)
        pruneCache();
    // The ".avc." marker in video filenames lets findVideoFile tell
    // H.264 downloads apart from legacy AV1 ones (see there).
    const QString outputTemplate =
        video ? outDir + "/%(id)s.video.avc.%(ext)s"
              : outDir + "/%(id)s." + audioFileTag(tier) + ".%(ext)s";


    auto buffer = std::make_shared<QByteArray>();
    auto lastPercent = std::make_shared<int>(-1);
    auto lastProgressMs = std::make_shared<qint64>(0);
    auto lastActivityMs = std::make_shared<qint64>(QDateTime::currentMSecsSinceEpoch());
    auto settled = std::make_shared<bool>(false);

    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    {
        DownloadEntry entry;
        entry.video = video;
        entry.forPlayback = forPlayback;
        inFlightDownloads().insert(key, entry);
    }
    // Inactivity watchdog: a download that produces no stdout for 120 s
    // is hung (slow-but-alive downloads keep printing progress and are
    // left alone). Parenting the timer to the process cleans it up.
    auto *watchdog = new QTimer(process);
    watchdog->setInterval(30000);
    connect(watchdog, &QTimer::timeout, process, [process, lastActivityMs] {
        if (process->state() == QProcess::Running
            && QDateTime::currentMSecsSinceEpoch() - *lastActivityMs > 120000)
            process->kill();
    });
    watchdog->start();

    connect(process, &QProcess::errorOccurred, this,
            [this, process, track, video, settled, key](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart && !*settled) {
                    *settled = true;
                    process->deleteLater();
                    DownloadEntry entry;
                    if (auto it = inFlightDownloads().find(key); it != inFlightDownloads().end()) {
                        entry = it.value();
                        inFlightDownloads().erase(it);
                    }
                    const QString message =
                        tr("Could not start yt-dlp: %1").arg(process->errorString());
                    if (video)
                        emit videoFailed(track, message);
                    else
                        emit audioFailed(track, message);
                    for (const auto &waiter : (video ? entry.videoWaiters : entry.audioWaiters)) {
                        if (video)
                            waiter.first->videoFailed(waiter.second, message);
                        else
                            waiter.first->audioFailed(waiter.second, message);
                    }
                }
            });

    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, process, buffer, lastPercent, lastProgressMs, lastActivityMs]() {
                buffer->append(process->readAllStandardOutput());
                *lastActivityMs = QDateTime::currentMSecsSinceEpoch();
                // Only the tail is ever parsed (progress %, final path);
                // don't retain a whole download's stdout in RAM.
                if (buffer->size() > 65536)
                    buffer->remove(0, buffer->size() - 65536);
                // Progress lines arrive per chunk; parsing/emitting at
                // most 4x/s is plenty for a percentage label.
                const qint64 nowMs = *lastActivityMs;
                if (nowMs - *lastProgressMs < 250)
                    return;
                *lastProgressMs = nowMs;
                static const QRegularExpression percentRe(
                    QStringLiteral("\\[download\\]\\s+(\\d+(?:\\.\\d+)?)%"));
                const QString tail = QString::fromUtf8(buffer->right(300));
                const auto match = percentRe.match(tail);
                if (match.hasMatch()) {
                    const int percent = qRound(match.captured(1).toDouble());
                    if (percent != *lastPercent) {
                        *lastPercent = percent;
                        emit audioProgress(tr("Downloading… %1%").arg(percent));
                    }
                }
                // Adaptive bitrate input: yt-dlp reports its measured
                // speed in the same progress lines ("at 1.23MiB/s").
                static const QRegularExpression speedRe(
                    QStringLiteral("\\]\\s+\\d+(?:\\.\\d+)?%[^\\n]*?\\bat\\s+([0-9]+(?:\\.[0-9]+)?)\\s*(B|KiB|MiB|GiB)/s"));
                const QString speedTail = QString::fromUtf8(buffer->right(4096));
                auto speedIt = speedRe.globalMatch(speedTail);
                QRegularExpressionMatch lastSpeed;
                while (speedIt.hasNext())
                    lastSpeed = speedIt.next();
                if (lastSpeed.hasMatch()) {
                    const double value = lastSpeed.captured(1).toDouble();
                    const QString unit = lastSpeed.captured(2);
                    const double multiplier = unit == QLatin1String("KiB")   ? 1024.0
                        : unit == QLatin1String("MiB")                       ? 1024.0 * 1024.0
                        : unit == QLatin1String("GiB")                       ? 1024.0 * 1024.0 * 1024.0
                                                                             : 1.0;
                    noteDownloadSpeed(value * multiplier);
                }
            });

    connect(process, &QProcess::finished, this,
            [this, process, buffer, track, videoId, video, settled, key, spotifyId,
             tier, outDir](int code, QProcess::ExitStatus status) {
                if (*settled)
                    return;
                *settled = true;
                const QByteArray err = process->readAllStandardError();
                process->deleteLater();

                DownloadEntry entry;
                if (auto it = inFlightDownloads().find(key); it != inFlightDownloads().end()) {
                    entry = it.value();
                    inFlightDownloads().erase(it);
                }

                auto fail = [this, &track, video, &entry](const QString &message) {
                    if (video)
                        emit videoFailed(track, message);
                    else
                        emit audioFailed(track, message);
                    for (const auto &waiter :
                         (video ? entry.videoWaiters : entry.audioWaiters)) {
                        if (video)
                            waiter.first->videoFailed(waiter.second, message);
                        else
                            waiter.first->audioFailed(waiter.second, message);
                    }
                };

                QString path;
                if (status != QProcess::NormalExit || code != 0) {
                    // Offline after raising the quality: a lower-quality
                    // copy in the cache still beats not playing at all.
                    path = video ? QString() : findCachedFile(videoId, 1);
                    if (path.isEmpty()) {
                        if (!spotifyId.isEmpty())
                            SpotifyTrackResolver::forgetMatch(spotifyId);
                        fail(tr("Download failed: %1")
                                 .arg(QString::fromUtf8(err).trimmed().right(400)));
                        return;
                    }
                } else {
                    path = video ? findVideoFile(videoId) : findCachedFile(videoId, tier);
                    if (!video && !path.isEmpty())
                        removeLowerTierAudio(videoId, tier, outDir);
                }
                if (path.isEmpty()) {

                    const QStringList lines = QString::fromUtf8(*buffer).split('\n', Qt::SkipEmptyParts);
                    for (int i = lines.size() - 1; i >= 0; --i) {
                        const QString candidate = lines.at(i).trimmed();
                        if (QFileInfo::exists(candidate)
                            && (!video || candidate.contains(QStringLiteral(".video.avc.")))) {
                            path = candidate;
                            break;
                        }
                    }
                }

                if (path.isEmpty()) {
                    fail(video
                             ? tr("Download finished but the video file was not found.")
                             : tr("Download finished but the audio file was not found."));
                    return;
                }

                Track ready = track;
                ready.localFile = path;
                if (video)
                    emit videoReady(ready, path);
                else
                    emit audioReady(ready, path);
                for (const auto &waiter : (video ? entry.videoWaiters : entry.audioWaiters)) {
                    Track waiterReady = waiter.second;
                    waiterReady.localFile = path;
                    if (video)
                        waiter.first->videoReady(waiterReady, path);
                    else
                        waiter.first->audioReady(waiterReady, path);
                }
                if (entry.forPlayback)
                    notePlayed(videoId);
            });

    QStringList args;
    if (video) {
        // Force H.264 (avc1): the unfiltered mp4 selector happily picks
        // AV1/VP9-in-MP4 streams, which Qt's Windows Media Foundation
        // backend cannot decode — the "music video" then never plays
        // (black surface / load error) even though the download worked.
        // Degrade height before giving up entirely (no playable avc =>
        // yt-dlp fails => caller falls back to audio-only playback).
        args << "-f" << "bv*[height<=720][ext=mp4][vcodec^=avc]+ba[ext=m4a]"
                        "/b[height<=720][ext=mp4][vcodec^=avc]"
                        "/bv*[height<=480][ext=mp4][vcodec^=avc]+ba[ext=m4a]"
                        "/b[height<=480][ext=mp4][vcodec^=avc]"
                        "/best[height<=720][vcodec^=avc]"
             << "--merge-output-format" << "mp4";
    } else {
        args << "-f" << audioFormatForQuality(effectiveQuality);
    }
    args << "--no-playlist"
         << "--no-warnings"
         << "--newline"
         // Downloads are their own resumable system (Android-method
         // hybrid): an interrupted transfer resumes from its .part
         // file instead of starting over.
         << "--continue";
    {
        QSettings s;
        if (s.value(QStringLiteral("youtube/sponsorBlockRemove"), false).toBool()) {
            args << "--sponsorblock-remove" << "sponsor,intro,outro,selfpromo,interaction";
        }
    }
    args << "-o" << outputTemplate
         << QStringLiteral("https://www.youtube.com/watch?v=%1").arg(videoId);
    process->start(executable(), args);
    // Downloads for the next looped/autoplayed track often run entirely
    // in the background; unthrottle the child so the transition is not
    // delayed indefinitely behind a tray-hidden window.
    disablePowerThrottlingForProcess(process->processId());
}

} // namespace moodify

