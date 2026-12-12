#include "LeadingSilence.h"

#include "Player.h"
#include "YtDlp.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>

namespace moodify::LeadingSilence {

bool isDownloadedSong(const QString &path)
{
    if (path.isEmpty() || path.contains(QStringLiteral("://")))
        return false;
    const QFileInfo info(path);
    const QString folder = QDir::cleanPath(info.absolutePath());
    const bool ours = folder.compare(QDir::cleanPath(YtDlp::cacheDir()), Qt::CaseInsensitive) == 0
                      || folder.compare(QDir::cleanPath(YtDlp::offlineDir()), Qt::CaseInsensitive) == 0;
    static const QRegularExpression videoId(QStringLiteral("^[A-Za-z0-9_-]{11}$"));
    return ours && videoId.match(info.fileName().section(QLatin1Char('.'), 0, 0)).hasMatch();
}

int skipFromSilenceDetect(const QString &ffmpegOutput)
{
    static const QRegularExpression startPattern(QStringLiteral(R"(silence_start:\s*(-?[0-9.]+))"));
    static const QRegularExpression endPattern(QStringLiteral(R"(silence_end:\s*([0-9.]+))"));
    const QRegularExpressionMatch start = startPattern.match(ffmpegOutput);
    // Only silence that begins the file; a pause later in the song is music.
    if (!start.hasMatch() || start.captured(1).toDouble() > 0.02)
        return 0;
    const QRegularExpressionMatch end = endPattern.match(ffmpegOutput, start.capturedEnd());
    // No end within the analyzed seconds: a long, deliberate silence.
    if (!end.hasMatch())
        return 0;
    const int silenceMs = qRound(end.captured(1).toDouble() * 1000.0);
    if (silenceMs < kMinSkipMs || silenceMs > kMaxSkipMs)
        return 0;
    return qMax(0, silenceMs - kKeepMs);
}

void detect(QObject *context, const QString &path, const std::function<void(int skipMs)> &done)
{
    static QHash<QString, int> cache;
    if (const auto it = cache.constFind(path); it != cache.constEnd()) {
        done(*it);
        return;
    }
    const QString ffmpeg = Player::ffmpegExecutable();
    if (ffmpeg.isEmpty()) {
        done(0);
        return;
    }
    auto *process = new QProcess(context);
    process->setProcessChannelMode(QProcess::MergedChannels);
    QObject::connect(process, &QProcess::finished, context, [process, path, done](int, QProcess::ExitStatus) {
        const int skip = skipFromSilenceDetect(QString::fromLocal8Bit(process->readAll()));
        process->deleteLater();
        cache.insert(path, skip);
        done(skip);
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [process, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        done(0);
    });
    process->start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-nostats"),
                            QStringLiteral("-t"), QString::number(kAnalyzedSeconds),
                            QStringLiteral("-i"), path,
                            QStringLiteral("-af"),
                            QStringLiteral("silencedetect=noise=%1dB:d=%2")
                                .arg(kNoiseFloorDb)
                                .arg(kMinSkipMs / 1000.0),
                            QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")});
}

} // namespace moodify::LeadingSilence
