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
#include <QUrl>

#include <memory>

namespace moodify {
namespace {

constexpr int kSearchTimeoutMs = 60000;
constexpr int kStallTimeoutMs = 120000;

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
    // Windows refuses these as file names, with or without an extension.
    static const QRegularExpression reserved(QStringLiteral(R"(^(con|prn|aux|nul|com\d|lpt\d)$)"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(out).hasMatch())
        out += QLatin1Char('_');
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

namespace {

QString normalizeForMatch(QString text)
{
    text = text.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(text.size());
    for (const QChar ch : std::as_const(text)) {
        if (ch.category() == QChar::Mark_NonSpacing)
            continue;
        out.append(ch.isLetterOrNumber() ? ch.toLower() : QLatin1Char(' '));
    }
    return out.simplified();
}

// "Song (feat. X) - Remastered 2011" -> "song": the part both services agree on.
QString baseTitle(QString title)
{
    static const QRegularExpression brackets(QStringLiteral(R"(\s*[\(\[][^\)\]]*[\)\]])"));
    title.remove(brackets);
    const int dash = title.indexOf(QStringLiteral(" - "));
    if (dash > 0)
        title = title.left(dash);
    return normalizeForMatch(title);
}

QString primaryArtist(const QString &artist)
{
    QString first = artist;
    for (const QString &separator : {QStringLiteral(","), QStringLiteral("&"),
                                     QStringLiteral(" feat"), QStringLiteral(" x ")}) {
        const int at = first.indexOf(separator, 0, Qt::CaseInsensitive);
        if (at > 0)
            first = first.left(at);
    }
    return normalizeForMatch(first);
}

QString printedField(const QString &value)
{
    const QString trimmed = value.trimmed();
    return trimmed == QLatin1String("NA") ? QString() : trimmed;
}

} // namespace

QString SpotifyDownloader::officialSearchUrl(const SpotifyTrackMeta &meta)
{
    const QString query = meta.artist.isEmpty()
        ? meta.title
        : meta.artist + QStringLiteral(" - ") + meta.title;
    return QStringLiteral("https://music.youtube.com/search?q=")
        + QString::fromLatin1(QUrl::toPercentEncoding(query)) + QStringLiteral("#songs");
}

bool SpotifyDownloader::titleMatches(const QString &candidateTitle, const QString &spotifyTitle)
{
    const QString base = baseTitle(spotifyTitle);
    if (base.isEmpty() || baseTitle(candidateTitle) != base)
        return false;
    static const QStringList variants{
        QStringLiteral("cover"),    QStringLiteral("remix"),     QStringLiteral("instrumental"),
        QStringLiteral("karaoke"),  QStringLiteral("live"),      QStringLiteral("acoustic"),
        QStringLiteral("sped"),     QStringLiteral("slowed"),    QStringLiteral("nightcore"),
        QStringLiteral("reverb"),   QStringLiteral("techno"),    QStringLiteral("mix"),
        QStringLiteral("extended"), QStringLiteral("demo"),      QStringLiteral("piano"),
        QStringLiteral("lofi"),     QStringLiteral("version"),   QStringLiteral("edit"),
        QStringLiteral("video"),    QStringLiteral("8d")};
    const QStringList candidateWords =
        normalizeForMatch(candidateTitle).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList spotifyWords =
        normalizeForMatch(spotifyTitle).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &word : variants) {
        if (candidateWords.contains(word) && !spotifyWords.contains(word))
            return false;
    }
    return true;
}

bool SpotifyDownloader::isOfficialMatch(const OfficialCandidate &candidate,
                                        const SpotifyTrackMeta &meta, int expectedSec)
{
    if (!titleMatches(candidate.title, meta.title))
        return false;
    const QString wanted = primaryArtist(meta.artist);
    if (!wanted.isEmpty()) {
        QString channel = candidate.artist;
        if (channel.endsWith(QStringLiteral(" - Topic")))
            channel.chop(8);
        const QStringList have =
            normalizeForMatch(channel).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const QStringList wantedWords = wanted.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString &word : wantedWords) {
            if (!have.contains(word))
                return false;
        }
    }
    if (expectedSec > 0 && candidate.durationSec > 0) {
        const int tolerance = qMax(4, qRound(expectedSec * 0.03));
        if (qAbs(candidate.durationSec - expectedSec) > tolerance)
            return false;
    }
    return true;
}

QVector<SpotifyDownloader::OfficialCandidate>
SpotifyDownloader::parseOfficialInfo(const QByteArray &output)
{
    QVector<OfficialCandidate> result;
    const QStringList lines = QString::fromUtf8(output).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QStringList fields = line.split(QLatin1Char('\t'));
        if (fields.size() < 5)
            continue;
        OfficialCandidate candidate;
        candidate.videoId = fields.at(0).trimmed();
        if (!looksLikeYoutubeId(candidate.videoId))
            continue;
        candidate.durationSec = qRound(printedField(fields.at(1)).toDouble());
        const QString artist = printedField(fields.at(2));
        candidate.artist = artist.isEmpty() ? printedField(fields.at(3)) : artist;
        candidate.title = printedField(fields.mid(4).join(QLatin1Char('\t')));
        result.append(candidate);
    }
    return result;
}

QString SpotifyDownloader::outputTemplateFor(const QString &stem)
{
    // yt-dlp expands %(field)s and printf sequences anywhere in -o, so a
    // literal % in a title or folder must be doubled.
    QString escaped = stem;
    escaped.replace(QLatin1Char('%'), QStringLiteral("%%"));
    return escaped + QStringLiteral(".%(ext)s");
}

QString SpotifyDownloader::existingDownload(const QString &mp3Path)
{
    if (QFileInfo::exists(mp3Path))
        return mp3Path;
    // Without ffmpeg yt-dlp keeps the source container. Compare names
    // instead of a wildcard so titles with [brackets] still match.
    const QFileInfo info(mp3Path);
    const QString prefix = info.completeBaseName() + QLatin1Char('.');
    static const QStringList audioSuffixes{QStringLiteral("m4a"), QStringLiteral("webm"),
                                           QStringLiteral("opus"), QStringLiteral("ogg"),
                                           QStringLiteral("aac"), QStringLiteral("flac")};
    const QDir dir = info.absoluteDir();
    const QStringList names = dir.entryList(QDir::Files);
    for (const QString &name : names) {
        if (!name.startsWith(prefix, Qt::CaseInsensitive))
            continue;
        if (audioSuffixes.contains(name.mid(prefix.size()).toLower()))
            return dir.absoluteFilePath(name);
    }
    return QString();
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
    const bool wasActive = m_running || !m_queue.isEmpty();
    m_queue.clear();
    ++m_jobSerial;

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
    m_currentJob.serial = ++m_jobSerial;
    m_running = true;

    // Skip when the file already exists. The user re-runs the download
    // by deleting the file first; no "overwrite" dialog needed yet. With
    // ffmpeg only the mp3 counts: a .webm left by a failed conversion
    // must not stop the retry.
    const QString existing = Player::ffmpegExecutable().isEmpty()
        ? existingDownload(m_currentJob.outputPath)
        : (QFileInfo::exists(m_currentJob.outputPath) ? m_currentJob.outputPath : QString());
    if (!existing.isEmpty()) {
        emit trackSkipped(m_currentJob.track, existing);
        ++m_doneInBatch;
        ++m_okInBatch;
        emitProgress(tr("Already downloaded"));
        m_running = false;
        scheduleNext();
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

    resolveSpotifyMeta(m_currentJob);
}

bool SpotifyDownloader::isCurrent(const Job &job) const
{
    return m_running && job.serial == m_currentJob.serial && job.serial == m_jobSerial;
}

void SpotifyDownloader::runYtDlpQuery(
    const QStringList &args, int timeoutMs,
    std::function<void(bool ok, const QByteArray &out, const QByteArray &err)> done)
{
    auto *process = new QProcess(this);
    m_process = process;
    auto settled = std::make_shared<bool>(false);
    QObject::connect(process, &QProcess::errorOccurred, this,
                     [this, process, settled, done](QProcess::ProcessError error) {
                         if (error != QProcess::FailedToStart || *settled)
                             return;
                         *settled = true;
                         if (m_process == process)
                             m_process = nullptr;
                         const QByteArray message = process->errorString().toUtf8();
                         process->deleteLater();
                         done(false, QByteArray(), message);
                     });
    QObject::connect(process, &QProcess::finished, this,
                     [this, process, settled, done](int code, QProcess::ExitStatus status) {
                         if (*settled)
                             return;
                         *settled = true;
                         const QByteArray out = process->readAllStandardOutput();
                         const QByteArray err = process->readAllStandardError();
                         if (m_process == process)
                             m_process = nullptr;
                         process->deleteLater();
                         done(status == QProcess::NormalExit && code == 0, out, err);
                     });
    process->start(YtDlp::executable(), args);
    QTimer::singleShot(timeoutMs, process, [process] {
        if (process->state() == QProcess::Running)
            process->kill();
    });
}

void SpotifyDownloader::resolveSpotifyMeta(const Job &job)
{
    if (YtDlp::executable().isEmpty()) {
        failCurrent(tr("yt-dlp was not found. Install it (winget install yt-dlp.yt-dlp)."));
        return;
    }

    // SpotifyTrackResolver::isTrackId rejects anything other than the
    // 22-char base62 id; the Track's own fields are the metadata then.
    if (!SpotifyTrackResolver::isTrackId(job.track.id)) {
        findOfficialTrack(job, {job.track.title, job.track.artist, job.track.durationSec},
                          job.track.durationSec);
        return;
    }

    if (!m_resolver)
        m_resolver = new SpotifyTrackResolver(this);
    emitProgress(tr("Reading the Spotify page for \"%1\"…").arg(job.track.title));
    m_resolver->fetchMeta(job.track.id, this, [this, job](const SpotifyTrackMeta &meta) {
        if (!isCurrent(job))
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
        findOfficialTrack(job, effective, expected);
    });
}

void SpotifyDownloader::findOfficialTrack(const Job &job, const SpotifyTrackMeta &meta,
                                          int expectedSec)
{
    emitProgress(tr("Looking for the official track of \"%1\"…").arg(job.track.title));
    runYtDlpQuery({QStringLiteral("--flat-playlist"), QStringLiteral("--dump-single-json"),
                   QStringLiteral("--no-warnings"), QStringLiteral("--playlist-end"),
                   QStringLiteral("5"), officialSearchUrl(meta)},
                  kSearchTimeoutMs,
                  [this, job, meta, expectedSec](bool ok, const QByteArray &out, const QByteArray &) {
                      if (!isCurrent(job))
                          return;
                      if (!ok) {
                          fallbackMatch(job, meta, expectedSec);
                          return;
                      }
                      const QStringList rejected = job.track.source == TrackSource::Spotify
                          ? SpotifyTrackResolver::rejectedIds(job.track.id)
                          : QStringList();
                      const QJsonArray entries = QJsonDocument::fromJson(out)
                                                     .object()
                                                     .value(QStringLiteral("entries"))
                                                     .toArray();
                      QStringList ids;
                      for (const QJsonValue &entry : entries) {
                          const QJsonObject object = entry.toObject();
                          const QString id = object.value(QStringLiteral("id")).toString();
                          if (!looksLikeYoutubeId(id) || rejected.contains(id))
                              continue;
                          if (!titleMatches(object.value(QStringLiteral("title")).toString(),
                                            meta.title))
                              continue;
                          ids.append(id);
                          if (ids.size() == 3)
                              break;
                      }
                      if (ids.isEmpty()) {
                          fallbackMatch(job, meta, expectedSec);
                          return;
                      }
                      verifyOfficialTrack(job, meta, expectedSec, ids);
                  });
}

void SpotifyDownloader::verifyOfficialTrack(const Job &job, const SpotifyTrackMeta &meta,
                                            int expectedSec, const QStringList &videoIds)
{
    QStringList args{QStringLiteral("--skip-download"), QStringLiteral("--no-warnings"),
                     QStringLiteral("--no-playlist"), QStringLiteral("--print"),
                     QStringLiteral("%(id)s\t%(duration)s\t%(artist)s\t%(channel)s\t%(title)s")};
    for (const QString &id : videoIds)
        args << QStringLiteral("https://music.youtube.com/watch?v=") + id;
    // A single unavailable video makes yt-dlp exit non-zero while the
    // others still printed, so the output is used either way.
    runYtDlpQuery(args, kSearchTimeoutMs,
                  [this, job, meta, expectedSec, videoIds](bool, const QByteArray &out,
                                                           const QByteArray &) {
                      if (!isCurrent(job))
                          return;
                      const QVector<OfficialCandidate> infos = parseOfficialInfo(out);
                      for (const QString &id : videoIds) {
                          for (const OfficialCandidate &candidate : infos) {
                              if (candidate.videoId != id)
                                  continue;
                              if (isOfficialMatch(candidate, meta, expectedSec)) {
                                  runYtDlp(job, id);
                                  return;
                              }
                          }
                      }
                      fallbackMatch(job, meta, expectedSec);
                  });
}

void SpotifyDownloader::fallbackMatch(const Job &job, const SpotifyTrackMeta &meta,
                                      int expectedSec)
{
    // Reuse the match playback already picked when it fits the song's
    // length, so the general search only runs for tracks never played.
    if (SpotifyTrackResolver::isTrackId(job.track.id)) {
        const SpotifyTrackResolver::Match cached =
            SpotifyTrackResolver::cachedMatch(job.track.id, expectedSec);
        if (!cached.videoId.isEmpty()) {
            runYtDlp(job, cached.videoId);
            return;
        }
    }
    searchYoutube(job, SpotifyTrackResolver::searchQuery(meta), expectedSec);
}

void SpotifyDownloader::searchYoutube(const Job &job, const QString &query,
                                      int expectedDurationSec, QStringList fallbacks,
                                      bool isFallback)
{
    emitProgress(tr("Finding a YouTube match for \"%1\"…").arg(job.track.title));
    runYtDlpQuery(
        {QStringLiteral("--flat-playlist"), QStringLiteral("--dump-single-json"),
         QStringLiteral("--no-warnings"),
         (isFallback ? QStringLiteral("ytsearch8:") : QStringLiteral("ytsearch3:")) + query},
        kSearchTimeoutMs,
        [this, job, expectedDurationSec, fallbacks, isFallback](
            bool ok, const QByteArray &out, const QByteArray &err) mutable {
            if (!isCurrent(job))
                return;
            if (!ok) {
                failCurrent(tr("YouTube match failed: %1")
                                .arg(QString::fromUtf8(err).trimmed().right(300)));
                return;
            }
            const QJsonArray entries =
                QJsonDocument::fromJson(out).object().value(QStringLiteral("entries")).toArray();
            QVector<YtSearchCandidate> candidates;
            for (const QJsonValue &entry : entries) {
                const QJsonObject object = entry.toObject();
                const QString id = object.value(QStringLiteral("id")).toString();
                if (id.isEmpty())
                    continue;
                candidates.append({id, object.value(QStringLiteral("title")).toString(),
                                   object.value(QStringLiteral("duration")).toDouble()});
            }
            if (job.track.source == TrackSource::Spotify) {
                candidates = SpotifyTrackResolver::withoutRejected(
                    candidates, SpotifyTrackResolver::rejectedIds(job.track.id));
            }
            if (isFallback)
                candidates = YtDlp::withTitleWords(candidates, job.track.title);
            if (candidates.isEmpty()) {
                if (!isFallback)
                    fallbacks = YtDlp::fallbackSearchQueries(job.track);
                if (!fallbacks.isEmpty()) {
                    const QString next = fallbacks.takeFirst();
                    searchYoutube(job, next, expectedDurationSec, fallbacks, true);
                    return;
                }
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
                    job.track.id, {match.videoId, match.title, int(match.durationSec)});
            }
            runYtDlp(job, match.videoId);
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
    const QString outputTemplate = outputTemplateFor(stem);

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
    auto stalled = std::make_shared<bool>(false);
    // Killed only when yt-dlp stops reporting, so long tracks on slow
    // connections are not cut off while they are still progressing.
    auto *watchdog = new QTimer(process);
    watchdog->setSingleShot(true);
    watchdog->setInterval(kStallTimeoutMs);
    QObject::connect(watchdog, &QTimer::timeout, process, [process, stalled] {
        if (process->state() == QProcess::Running) {
            *stalled = true;
            process->kill();
        }
    });

    QObject::connect(process, &QProcess::readyReadStandardOutput, this,
                     [this, process, buffer, lastPercent, watchdog] {
                         watchdog->start();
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
                     [this, process, job, settled, stalled](int code,
                                                             QProcess::ExitStatus status) {
                         if (*settled)
                             return;
                         *settled = true;
                         const QByteArray err = process->readAllStandardError();
                         if (m_process == process)
                             m_process = nullptr;
                         process->deleteLater();

                         if (*stalled) {
                             failCurrent(tr("Download stalled: yt-dlp reported no progress for %1 s.")
                                             .arg(kStallTimeoutMs / 1000));
                             return;
                         }
                         if (status != QProcess::NormalExit || code != 0) {
                             failCurrent(tr("Download failed: %1")
                                             .arg(QString::fromUtf8(err).trimmed().right(300)));
                             return;
                         }

                         const QString produced = existingDownload(job.outputPath);
                         if (produced.isEmpty()) {
                             failCurrent(tr("Download finished but the file was not found."));
                             return;
                         }
                         finishJob(true, QString(), produced);
                     });

    process->start(exe, args);
    watchdog->start();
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

    scheduleNext();
}

// The next job starts from the event loop, never from inside this one's
// stack: a batch where every song fails at once (yt-dlp missing) would
// otherwise recurse once per song.
void SpotifyDownloader::scheduleNext()
{
    const quint64 serial = m_jobSerial;
    QTimer::singleShot(0, this, [this, serial] {
        if (serial == m_jobSerial)
            startNext();
    });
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
