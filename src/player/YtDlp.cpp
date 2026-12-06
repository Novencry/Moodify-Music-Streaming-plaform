#include "YtDlp.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>

#include <memory>



namespace moodify {
YtDlp::YtDlp(QObject *parent) : QObject(parent) {
    QDir().mkpath(cacheDir());
}

QString YtDlp::cacheDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + "/MusicPlayer";
    return base + "/audio";
}

QString YtDlp::findExecutable() {
    static QString cached;
    if (!cached.isEmpty())
        return cached;

    const QString fromEnv = qEnvironmentVariable("YTDLP_PATH");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv))
        return cached = fromEnv;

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
    const QString candidate = cacheDir() + QLatin1Char('/') + id + QStringLiteral(".video.mp4");
    return QFileInfo::exists(candidate) ? candidate : QString();
}

QString YtDlp::findCachedFile(const QString &id) {
    if (id.isEmpty())
        return {};
    QDir dir(cacheDir());
    const QFileInfoList entries = dir.entryInfoList({id + ".*"}, QDir::Files, QDir::Time);
    for (const QFileInfo &fi : entries) {

        if (fi.suffix().compare("part", Qt::CaseInsensitive) == 0)
            continue;
        if (fi.fileName().startsWith(id + "."))
            return fi.absoluteFilePath();
    }
    return {};
}

void YtDlp::search(const QString &query, int maxResults) {
    const QString exe = executable();
    if (exe.isEmpty()) {
        emit searchFailed(tr("yt-dlp was not found. Install it (winget install yt-dlp.yt-dlp) "
                             "or set the YTDLP_PATH environment variable."));
        return;
    }

    if (m_searchProcess) {

        m_searchProcess->disconnect(this);
        m_searchProcess->kill();
        m_searchProcess->deleteLater();
        m_searchProcess = nullptr;
    }

    auto *process = new QProcess(this);
    m_searchProcess = process;

    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            if (m_searchProcess == process)
                m_searchProcess = nullptr;
            emit searchFailed(tr("Could not start yt-dlp: %1").arg(process->errorString()));
            process->deleteLater();
        }
    });

    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        const QByteArray out = process->readAllStandardOutput();
        const QByteArray err = process->readAllStandardError();
        if (m_searchProcess == process)
            m_searchProcess = nullptr;
        process->deleteLater();

        if (status != QProcess::NormalExit || code != 0) {
            emit searchFailed(tr("YouTube search failed: %1")
                                  .arg(QString::fromUtf8(err).trimmed().right(400)));
            return;
        }
        parseSearchOutput(out);
    });

    process->start(exe, {"--flat-playlist", "--dump-single-json", "--no-warnings",
                         QStringLiteral("ytsearch%1:%2").arg(maxResults).arg(query)});
}

void YtDlp::parseSearchOutput(const QByteArray &json) {
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (doc.isNull() || !doc.isObject()) {
        emit searchFailed(tr("Unexpected output from yt-dlp: %1").arg(parseError.errorString()));
        return;
    }

    const QJsonArray entries = doc.object().value("entries").toArray();
    QVector<Track> tracks;
    tracks.reserve(entries.size());

    static const QRegularExpression topicSuffix("\\s*-\\s*Topic$");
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

    emit searchFinished(tracks);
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

void YtDlp::fetchAudio(const Track &track, bool prefetch) {
    const QString exe = executable();
    if (exe.isEmpty()) {
        emit audioFailed(track, tr("yt-dlp was not found. Install it or set YTDLP_PATH."));
        return;
    }

    if (track.source == TrackSource::Spotify) {

        emit audioProgress(tr("Finding a YouTube match for \"%1\"…").arg(track.searchQuery()));
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, this,
                [this, process, track, prefetch](int code, QProcess::ExitStatus status) mutable {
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
                    if (entries.isEmpty()) {
                        emit audioFailed(track, tr("No YouTube match found for \"%1\".")
                                                    .arg(track.searchQuery()));
                        return;
                    }

                    const QJsonObject match = entries.first().toObject();
                    const QString videoId = match.value("id").toString();
                    if (videoId.isEmpty()) {
                        emit audioFailed(track, tr("No playable YouTube match found."));
                        return;
                    }

                    if (prefetch) {
                        const double matchDuration = match.value("duration").toDouble();
                        const bool muchLongerThanSong = track.durationSec <= 0
                            || matchDuration > track.durationSec * 2.0 + 120;
                        if (matchDuration > 1200 && muchLongerThanSong) {
                            emit audioFailed(track, tr("Prefetch skipped \"%1\": matched video "
                                                       "is much longer than the song.")
                                                  .arg(track.searchQuery()));
                            return;
                        }
                    }

                    Track resolved = track;
                    resolved.id = videoId;
                    resolved.source = TrackSource::YouTube;


                    resolved.title = track.title
                        + variantSuffixForTitle(match.value("title").toString(), track.title);
                    if (resolved.artworkUrl.isEmpty())
                        resolved.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/mqdefault.jpg").arg(videoId);

                    emit audioProgress(tr("Downloading \"%1\"…").arg(resolved.title));
                    downloadVideo(resolved, videoId);
                });

        process->start(exe, {"--flat-playlist", "--dump-single-json", "--no-warnings",
                             QStringLiteral("ytsearch1:%1").arg(track.searchQuery())});
        return;
    }

    downloadVideo(track, track.id);
}

void YtDlp::fetchVideo(const Track &track) {
    const QString exe = executable();
    if (exe.isEmpty()) {
        emit videoFailed(track, tr("yt-dlp was not found. Install it or set YTDLP_PATH."));
        return;
    }

    if (track.source == TrackSource::Spotify) {
        emit audioProgress(tr("Finding the music video for \"%1\"…").arg(track.searchQuery()));
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, this,
                [this, process, track](int code, QProcess::ExitStatus status) {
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

                    Track resolved = track;
                    resolved.id = videoId;
                    resolved.source = TrackSource::YouTube;
                    resolved.title = track.title
                        + variantSuffixForTitle(match.value("title").toString(), track.title);
                    if (resolved.artworkUrl.isEmpty())
                        resolved.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(videoId);

                    emit audioProgress(tr("Downloading music video \"%1\"…").arg(resolved.title));
                    downloadVideo(resolved, videoId, true);
                });

        process->start(exe, {"--flat-playlist", "--dump-single-json", "--no-warnings",
                             QStringLiteral("ytsearch1:%1 official music video").arg(track.searchQuery())});
        return;
    }

    downloadVideo(track, track.id, true);
}

void YtDlp::downloadVideo(const Track &track, const QString &videoId, bool video) {
    const QString cached = video ? findVideoFile(videoId) : findCachedFile(videoId);
    if (!cached.isEmpty()) {
        Track ready = track;
        ready.localFile = cached;
        if (video)
            emit videoReady(ready, cached);
        else
            emit audioReady(ready, cached);
        return;
    }

    QDir().mkpath(cacheDir());
    const QString outputTemplate =
        video ? cacheDir() + "/%(id)s.video.%(ext)s" : cacheDir() + "/%(id)s.%(ext)s";


    auto buffer = std::make_shared<QByteArray>();
    auto lastPercent = std::make_shared<int>(-1);

    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::SeparateChannels);

    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, process, buffer, lastPercent]() {
                buffer->append(process->readAllStandardOutput());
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
            });

    connect(process, &QProcess::finished, this,
            [this, process, buffer, track, videoId, video](int code, QProcess::ExitStatus status) {
                const QByteArray err = process->readAllStandardError();
                process->deleteLater();

                auto fail = [this, &track, video](const QString &message) {
                    if (video)
                        emit videoFailed(track, message);
                    else
                        emit audioFailed(track, message);
                };

                if (status != QProcess::NormalExit || code != 0) {
                    fail(tr("Download failed: %1")
                             .arg(QString::fromUtf8(err).trimmed().right(400)));
                    return;
                }

                QString path = video ? findVideoFile(videoId) : findCachedFile(videoId);
                if (path.isEmpty()) {

                    const QStringList lines = QString::fromUtf8(*buffer).split('\n', Qt::SkipEmptyParts);
                    for (int i = lines.size() - 1; i >= 0; --i) {
                        const QString candidate = lines.at(i).trimmed();
                        if (QFileInfo::exists(candidate)
                            && (!video || candidate.contains(QStringLiteral(".video.")))) {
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
            });

    QStringList args;
    if (video) {
        args << "-f" << "bv*[height<=720][ext=mp4]+ba[ext=m4a]/b[height<=720][ext=mp4]/best[height<=720]"
             << "--merge-output-format" << "mp4";
    } else {
        args << "-f" << "bestaudio[ext=m4a]/bestaudio/best";
    }
    args << "--no-playlist"
         << "--no-warnings"
         << "--newline";
    {
        QSettings s;
        if (s.value(QStringLiteral("youtube/sponsorBlockRemove"), false).toBool()) {
            args << "--sponsorblock-remove" << "sponsor,intro,outro,selfpromo,interaction";
        }
    }
    args << "-o" << outputTemplate
         << QStringLiteral("https://www.youtube.com/watch?v=%1").arg(videoId);
    process->start(executable(), args);
}

} // namespace moodify

