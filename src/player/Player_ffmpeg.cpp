#include "Player.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>

namespace moodify {
QString Player::ffmpegExecutable() {
    static QString cached;
    if (!cached.isEmpty())
        return cached;

    const QString fromEnv = qEnvironmentVariable("FFMPEG_PATH");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv))
        return cached = fromEnv;

    // Updater-managed pinned copy (MoodifyUpdater downloads it there
    // only when no usable copy exists anywhere). Wins over PATH so the
    // shipped FFmpeg version is the one the DSP pipeline is tested with.
    const QString managedTools =
        qEnvironmentVariable("LOCALAPPDATA") + "/Moodify/tools/ffmpeg.exe";
    if (QFileInfo::exists(managedTools))
        return cached = managedTools;

    const QString onPath = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!onPath.isEmpty())
        return cached = onPath;

    const QStringList candidates = {
        qEnvironmentVariable("LOCALAPPDATA") + "/Microsoft/WinGet/Links/ffmpeg.exe",
        qEnvironmentVariable("USERPROFILE") + "/scoop/shims/ffmpeg.exe",
        QStringLiteral("C:/ProgramData/chocolatey/bin/ffmpeg.exe"),
        QCoreApplication::applicationDirPath() + "/ffmpeg.exe",
    };
    for (const QString &c : candidates) {
        if (QFileInfo::exists(c))
            return cached = c;
    }

    QDir pkgDir(qEnvironmentVariable("LOCALAPPDATA") + "/Microsoft/WinGet/Packages");
    const QStringList dirs = pkgDir.entryList({QStringLiteral("Gyan.FFmpeg*")}, QDir::Dirs);
    for (const QString &d : dirs) {
        const QDir sub(pkgDir.absoluteFilePath(d));
        const QStringList subs = sub.entryList({QStringLiteral("ffmpeg-*")}, QDir::Dirs);
        for (const QString &s : subs) {
            const QString exe = sub.absoluteFilePath(s + QStringLiteral("/bin/ffmpeg.exe"));
            if (QFileInfo::exists(exe))
                return cached = exe;
        }
    }
    return {};
}

} // namespace moodify