#include "SpotifyDownloader.h"

#include "Player.h"
#include "SpotifyTrackResolver.h"
#include "YtDlp.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

namespace moodify {
namespace {

constexpr int kSearchTimeoutMs = 60000;
constexpr int kDownloadTimeoutMs = 300000;

QString settingsKey()
{
    return QStringLiteral("moodify/download/targetDir");
}

bool looksLikeYoutubeId(const QString &id)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_-]{11}$"));
    return re.match(id).hasMatch();
}

} // namespace

SpotifyDownloader::SpotifyDownloader(QObject *parent) : QObject(parent) {}

QString SpotifyDownloader::defaultTargetDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (base.isEmpty())
        base = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (base.isEmpty())
        base = QDir::homePath();
    return base + QStringLiteral("/Moodify");
}

QString SpotifyDownloader::targetDir()
{
    const QString stored = QSettings().value(settingsKey()).toString().trimmed();
    return stored.isEmpty() ? defaultTargetDir() : stored;
}

void SpotifyDownloader::setTargetDir(const QString &dir)
{
    QSettings settings;
    if (dir.trimmed().isEmpty())
        settings.remove(settingsKey());
    else
        settings.setValue(settingsKey(), dir);
}

QString SpotifyDownloader::sanitizeFilename(const QString &text)
{
    // Windows-reserved characters plus control chars. Collapse runs of
    // whitespace so "Artist  -  Title" renders cleanly on disk.
    static const QRegularExpression forbidden(QStringLiteral(R"([\\/:*?"<>|\x00-\x1F])"));
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    QString out = text;
    out.replace(forbidden, QStringLiteral("_"));
    out.replace(whitespace, QStringLiteral(" "));
    out = out.trimmed();
    if (out.size() > 120)
        out = out.left(120).trimmed();
    if (out.isEmpty())
        out = QStringLiteral("track");
    return out;
}

QString SpotifyDownloader::outputPath(const QString &dir, const Track &track)
{
    const QString artist = sanitizeFilename(track.artist);
    const QString title = sanitizeFilename(track.title);
    const QString base = track.artist.isEmpty()
        ? title
        : artist + QStringLiteral(" - ") + title;
    return dir + QLatin1Char('/') + base + QStringLiteral(".mp3");
}

void SpotifyDownloader::enqueue(const Track &track)
{
    enqueue(QVector<Track>{track});
}

void SpotifyDownloader::enqueue(const QVector<Track> &tracks)
{
    if (tracks.isEmpty())
        return;

    const QString dir = targetDir();
    QDir().mkpath(dir);

    const bool wasIdle = !m_running && m_queue.isEmpty();
    if (wasIdle) {
        m_doneInBatch = 0;
        m_okInBatch = 0;
        m_failedInBatch = 0;
        m_totalInBatch = 0;
    }

    int added = 0;
    for (const Track &track : tracks) {
        if (track.title.trimmed().isEmpty())
            continue;
        if (track.source != TrackSource::Spotify && track.source != TrackSource::YouTube) {
            emit trackFailed(track, tr("Only Spotify or YouTube tracks can be downloaded."));
            continue;
        }
        Job job;
        job.track = track;
        job.outputPath = outputPath(dir, track);
        m_queue.enqueue(job);
        ++added;
    }

    if (added == 0)
        return;

    m_totalInBatch += added;
    if (wasIdle)
        emit batchStarted(m_totalInBatch);
    if (!m_running)
        startNext();
}

void SpotifyDownloader::cancelAll()
{
    const int wasInBatch = m_totalInBatch;
    const bool wasActive = m_running || !m_queue.isEmpty();
    m_queue.clear();

    if (m_process) {
        QProcess *dying = m_process;
        m_process = nullptr;
        dying->disconnect(this);
        QObject::connect(dying, &QProcess::finished, dying, &QObject::deleteLater);
        if (dying->state() != QProcess::NotRunning)
            dying->kill();
        else
            dying->deleteLater();
    }
    m_running = false;

    if (wasActive) {
        emit batchFinished(m_okInBatch, m_failedInBatch);
        m_totalInBatch = 0;
        m_doneInBatch = 0;
        m_okInBatch = 0;
        m_failedInBatch = 0;
    }
    Q_UNUSED(wasInBatch);
}

void SpotifyDownloader::startNext()
{
    if (m_running)
        return;
    if (m_queue.isEmpty()) {
        const int ok = m_okInBatch;
        const int failed = m_failedInBatch;
        m_totalInBatch = 0;
        m_doneInBatch = 0;
        m_okInBatch = 0;
        m_failedInBatch = 0;
        emit batchFinished(ok, failed);
        return;
    }

    m_currentJob = m_queue.dequeue();
    m_running = true;

    // Skip when the file already exists. The user re-runs the download
    // by deleting the mp3 first; no "overwrite" dialog needed yet.
    if (QFileInfo::exists(m_currentJob.outputPath)) {
        emit trackSkipped(m_currentJob.track, m_currentJob.outputPath);
        ++m_doneInBatch;
        ++m_okInBatch;
        emitProgress(tr("Already downloaded"));
        m_running = false;
        QTimer::singleShot(0, this, [this] { startNext(); });
        return;
    }

    emitProgress(tr("Resolving \"%1\"…").arg(m_currentJob.track.title));

    if (m_currentJob.track.source == TrackSource::YouTube) {
        // YouTube tracks skip the Spotify page scrape and the YouTube
        // search entirely: the id in the Track is already a video id.
        if (!looksLikeYoutubeId(m_currentJob.track.id)) {
            failCurrent(tr("YouTube track has no video id."));
            return;
        }
        runYtDlp(m_currentJob, m_currentJob.track.id);
        return;
    }

    // Spotify: reuse the match SpotifyTrackResolver already picked for
    // playback when present, so the downloader never has to re-resolve.
    const SpotifyTrackResolver::Match cached =
        SpotifyTrackResolver::cachedMatch(m_currentJob.track.id, m_currentJob.track.durationSec);
    if (!cached.videoId.isEmpty()) {
        runYtDlp(m_currentJob, cached.videoId);
        return;
    }

    resolveSpotifyMeta(m_currentJob);
}

void SpotifyDownloader::resolveSpotifyMeta(const Job &job)
{
    if (!m_resolver)
        m_resolver = new SpotifyTrackResolver(this);
    emitProgress(tr("Reading the Spotify page for \"%1\"…").arg(job.track.title));

    // SpotifyTrackResolver::isTrackId rejects anything other than the
    // 22-char base62 id; fall back to the Track's own fields if so.
    if (!SpotifyTrackResolver::isTrackId(job.track.id)) {
        const QString query = job.track.artist.isEmpty()
            ? job.track.title
            : job.track.artist + QStringLiteral(" - ") + job.track.title;
        searchYoutube(job, query + QStringLiteral(" audio"), job.track.durationSec);
        return;
    }

    m_resolver->fetchMeta(job.track.id, this, [this, job](const SpotifyTrackMeta &meta) {
        if (!m_running || job.outputPath != m_currentJob.outputPath)
            return;
        SpotifyTrackMeta effective = meta;
        if (!effective.isValid()) {
            // Scrape failed (Spotify served a shell page / network error):
            // use the embed-side metadata the import already captured.
            effective.title = job.track.title;
            effective.artist = job.track.artist;
            effective.durationSec = job.track.durationSec;
        }
        if (!effective.isValid()) {
            failCurrent(tr("Could not read the Spotify page."));
            return;
        }
        const int expected = job.track.durationSec > 0 ? job.track.durationSec
                                                       : effective.durationSec;
        searchYoutube(job, SpotifyTrackResolver::searchQuery(effective), expected);
    });
}

void SpotifyDownloader::searchYoutube(const Job &job, const QString &query,
                                      int expectedDurationSec)
{
    const QString exe = YtDlp::executable();
    if (exe.isEmpty()) {
        failCurrent(tr("yt-dlp was not found. Install it (winget install yt-dlp.yt-dlp)."));
        return;
    }

    emitProgress(tr("Finding a YouTube match for \"%1\"…").arg(job.track.title));

    auto *process = new QProcess(this);
    m_process = process;
    auto settled = std::make_shared<bool>(false);
    QObject::connect(process, &QProcess::errorOccurred, this,
                     [this, process, settled](QProcess::ProcessError error) {
                         if (error != QProcess::FailedToStart || *settled)
                             return;
                         *settled = true;
                         if (m_process == process)
                             m_process = nullptr;
                         const QString message = tr("Could not start yt-dlp: %1")
                                                     .arg(process->errorString());
                         process->deleteLater();
                         failCurrent(message);
                     });
    QObject::connect(process, &QProcess::finished, this,
                     [this, process, job, expectedDurationSec, settled](
                         int code, QProcess::ExitStatus status) {
                         if (*settled)
                             return;
                         *settled = true;
                         const QByteArray out = process->readAllStandardOutput();
                         const QByteArray err = process->readAllStandardError();
                         if (m_process == process)
                             m_process = nullptr;
                         process->deleteLater();

                         if (status != QProcess::NormalExit || code != 0) {
                             failCurrent(tr("YouTube match failed: %1")
                                             .arg(QString::fromUtf8(err).trimmed().right(300)));
                             return;
                         }

                         const QJsonArray entries = QJsonDocument::fromJson(out)
                                                        .object()
                                                        .value(QStringLiteral("entries"))
                                                        .toArray();
                         QVector<YtSearchCandidate> candidates;
                         for (const QJsonValue &entry : entries) {
                             const QJsonObject object = entry.toObject();
                             const QString id = object.value(QStringLiteral("id")).toString();
                             if (id.isEmpty())
                                 continue;
                             candidates.append({id,
                                                object.value(QStringLiteral("title")).toString(),
                                                object.value(QStringLiteral("duration")).toDouble()});
                         }
                         if (job.track.source == TrackSource::Spotify) {
                             candidates = SpotifyTrackResolver::withoutRejected(
                                 candidates, SpotifyTrackResolver::rejectedIds(job.track.id));
                         }
                         if (candidates.isEmpty()) {
                             failCurrent(tr("No YouTube match found."));
                             return;
                         }
                         const int picked = YtDlp::pickSearchMatch(candidates, expectedDurationSec);
                         if (picked < 0) {
                             failCurrent(tr("No YouTube result matches the song length."));
                             return;
                         }
                         const YtSearchCandidate &match = candidates.at(picked);
                         if (job.track.source == TrackSource::Spotify) {
                             SpotifyTrackResolver::rememberMatch(
                                 job.track.id,
                                 {match.videoId, match.title, int(match.durationSec)});
                         }
                         runYtDlp(job, match.videoId);
                     });

    process->start(exe, {QStringLiteral("--flat-playlist"),
                         QStringLiteral("--dump-single-json"),
                         QStringLiteral("--no-warnings"),
                         QStringLiteral("ytsearch3:") + query});
    QTimer::singleShot(kSearchTimeoutMs, process, [process] {
        if (process->state() == QProcess::Running)
            process->kill();
    });
}

void SpotifyDownloader::runYtDlp(const Job &job, const QString &videoId)
{
    const QString exe = YtDlp::executable();
    if (exe.isEmpty()) {
        failCurrent(tr("yt-dlp was not found."));
        return;
    }

    emitProgress(tr("Downloading \"%1\"…").arg(job.track.title));

    QDir().mkpath(QFileInfo(job.outputPath).absolutePath());

    // yt-dlp templates: %(ext)s picks up the final extension after
    // post-processing. Strip the trailing ".mp3" we added in outputPath
    // and let yt-dlp fill it in; with ffmpeg available it reaches mp3,
    // without it the file lands as the source container.
    QString stem = job.outputPath;
    if (stem.endsWith(QStringLiteral(".mp3"), Qt::CaseInsensitive))
        stem.chop(4);
    const QString outputTemplate = stem + QStringLiteral(".%(ext)s");

    const QString ffmpeg = Player::ffmpegExecutable();

    QStringList args;
    args << QStringLiteral("-f") << QStringLiteral("bestaudio/best")
         << QStringLiteral("--no-playlist")
         << QStringLiteral("--no-warnings")
         << QStringLiteral("--newline");
    if (!ffmpeg.isEmpty()) {
        // Transcode to mp3 at the best available quality and tag the file
        // so other players (Explorer previews, car stereos) show the title.
        args << QStringLiteral("-x")
             << QStringLiteral("--audio-format") << QStringLiteral("mp3")
             << QStringLiteral("--audio-quality") << QStringLiteral("0")
             << QStringLiteral("--embed-metadata")
             << QStringLiteral("--embed-thumbnail")
             << QStringLiteral("--ffmpeg-location") << QFileInfo(ffmpeg).absolutePath();
    }
    args << QStringLiteral("-o") << outputTemplate
         << QStringLiteral("https://www.youtube.com/watch?v=") + videoId;

    auto *process = new QProcess(this);
    m_process = process;
    auto settled = std::make_shared<bool>(false);
    auto buffer = std::make_shared<QByteArray>();
    auto lastPercent = std::make_shared<int>(-1);

    QObject::connect(process, &QProcess::readyReadStandardOutput, this,
                     [this, process, buffer, lastPercent] {
                         buffer->append(process->readAllStandardOutput());
                         if (buffer->size() > 65536)
                             buffer->remove(0, buffer->size() - 65536);
                         static const QRegularExpression percentRe(
                             QStringLiteral(R"(\[download\]\s+(\d+(?:\.\d+)?)%)"));
                         const QString tail = QString::fromUtf8(buffer->right(300));
                         const auto match = percentRe.match(tail);
                         if (!match.hasMatch())
                             return;
                         const int percent = qRound(match.captured(1).toDouble());
                         if (percent == *lastPercent)
                             return;
                         *lastPercent = percent;
                         emitProgress(tr("Downloading \"%1\"… %2%")
                                          .arg(m_currentJob.track.title)
                                          .arg(percent));
                     });

    QObject::connect(process, &QProcess::errorOccurred, this,
                     [this, process, settled](QProcess::ProcessError error) {
                         if (error != QProcess::FailedToStart || *settled)
                             return;
                         *settled = true;
                         if (m_process == process)
                             m_process = nullptr;
                         const QString message = tr("Could not start yt-dlp: %1")
                                                     .arg(process->errorString());
                         process->deleteLater();
                         failCurrent(message);
                     });

    QObject::connect(process, &QProcess::finished, this,
                     [this, process, job, stem, ffmpeg, settled](int code,
                                                                  QProcess::ExitStatus status) {
                         if (*settled)
                             return;
                         *settled = true;
                         const QByteArray err = process->readAllStandardError();
                         if (m_process == process)
                             m_process = nullptr;
                         process->deleteLater();

                         if (status != QProcess::NormalExit || code != 0) {
                             failCurrent(tr("Download failed: %1")
                                             .arg(QString::fromUtf8(err).trimmed().right(300)));
                             return;
                         }

                         // Resolve what yt-dlp actually wrote — with ffmpeg
                         // the mp3 is there; without it, the file is the
                         // source container (webm/m4a).
                         QString produced = job.outputPath;
                         if (!QFileInfo::exists(produced) && ffmpeg.isEmpty()) {
                             const QFileInfo stemInfo(stem);
                             const QDir dir = stemInfo.absoluteDir();
                             const QStringList siblings = dir.entryList(
                                 {stemInfo.fileName() + QStringLiteral(".*")}, QDir::Files);
                             for (const QString &name : siblings) {
                                 if (name.endsWith(QStringLiteral(".part"),
                                                    Qt::CaseInsensitive)
                                     || name.endsWith(QStringLiteral(".ytdl"),
                                                       Qt::CaseInsensitive))
                                     continue;
                                 produced = dir.absoluteFilePath(name);
                                 break;
                             }
                         }
                         if (!QFileInfo::exists(produced)) {
                             failCurrent(tr("Download finished but the file was not found."));
                             return;
                         }
                         finishJob(true, QString(), produced);
                     });

    process->start(exe, args);
    QTimer::singleShot(kDownloadTimeoutMs, process, [process] {
        if (process->state() == QProcess::Running)
            process->kill();
    });
}

void SpotifyDownloader::finishJob(bool ok, const QString &message, const QString &localPath)
{
    const Track track = m_currentJob.track;
    const QString path = localPath.isEmpty() ? m_currentJob.outputPath : localPath;
    m_running = false;
    ++m_doneInBatch;

    if (ok) {
        ++m_okInBatch;
        emit trackDownloaded(track, path);
        emitProgress(tr("Saved \"%1\"").arg(track.title));
    } else {
        ++m_failedInBatch;
        emit trackFailed(track, message);
        emitProgress(message);
    }

    startNext();
}

void SpotifyDownloader::emitProgress(const QString &status)
{
    emit progress(m_doneInBatch, m_totalInBatch, status);
}

void SpotifyDownloader::failCurrent(const QString &error)
{
    finishJob(false, error, QString());
}

} // namespace moodify
