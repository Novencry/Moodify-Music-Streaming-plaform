#include "BotInstaller.h"

#include "DiscordBotSetup.h"
#include "Player.h"
#include "YtDlp.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <memory>

namespace moodify {

namespace {
const QString kBundleRoot = QStringLiteral(":/moodify-bot");

// Node.js 24 LTS: the version the bot is tested with. Checksums from
// https://nodejs.org/dist/v24.24.0/SHASUMS256.txt (2026-12-13).
const QString kNodeVersion = QStringLiteral("v24.24.0");
const QByteArray kNodeX64Sha256 = "97cde0e6f2bfc44422cdb37ea507ca06f257b8bd70852ee532d44684e46561fc";
const QByteArray kNodeArm64Sha256 = "e182bd1026a6811c5ef22d8380dcc0bbb78006f752ee911f830f9b418e0da22f";

QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeFile(const QString &path, const QByteArray &data, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(path), file.errorString());
        return false;
    }
    return true;
}

QString lastLine(const QString &output)
{
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last().trimmed();
}
} // namespace

BotInstaller::BotInstaller(QObject *parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {}

QString BotInstaller::installRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Moodify");
}

QString BotInstaller::botDir(const QString &root)
{
    return root + QStringLiteral("/bot");
}

QString BotInstaller::nodeDir(const QString &root)
{
    return root + QStringLiteral("/node");
}

QString BotInstaller::privateNodeExecutable(const QString &root)
{
    const QString exe = nodeDir(root) + QLatin1Char('/') + nodeRelease().folder + QStringLiteral("/node.exe");
    return QFileInfo::exists(exe) ? exe : QString();
}

QString BotInstaller::embeddedVersion()
{
    return QStringLiteral(MOODIFY_BOT_VERSION);
}

QString BotInstaller::installedVersion(const QString &dir)
{
    const QJsonObject package =
        QJsonDocument::fromJson(readAll(dir + QStringLiteral("/package.json"))).object();
    return package.value(QStringLiteral("version")).toString();
}

bool BotInstaller::isInstalled(const QString &root)
{
    return DiscordBotSetup::isBotDir(botDir(root));
}

bool BotInstaller::updateAvailable(const QString &root)
{
    return isInstalled(root) && installedVersion(botDir(root)) != embeddedVersion();
}

BotInstaller::NodeRelease BotInstaller::nodeRelease()
{
    const bool arm = QSysInfo::currentCpuArchitecture().startsWith(QLatin1String("arm"));
    const QString platform = arm ? QStringLiteral("win-arm64") : QStringLiteral("win-x64");
    const QString folder = QStringLiteral("node-%1-%2").arg(kNodeVersion, platform);
    return {kNodeVersion,
            QStringLiteral("https://nodejs.org/dist/%1/%2.zip").arg(kNodeVersion, folder),
            arm ? kNodeArm64Sha256 : kNodeX64Sha256, folder};
}

bool BotInstaller::unpackBundle(const QString &root, QString *error, bool *lockChanged)
{
    const QString lockPath = botDir(root) + QStringLiteral("/package-lock.json");
    const QByteArray oldLock = readAll(lockPath);
    // Old sources go first so a file removed from the bundle does not linger;
    // .env, data/ and node_modules/ stay.
    QDir(botDir(root) + QStringLiteral("/src")).removeRecursively();

    QDirIterator it(kBundleRoot, QDir::Files, QDirIterator::Subdirectories);
    int copied = 0;
    while (it.hasNext()) {
        const QString source = it.next();
        const QString relative = source.mid(kBundleRoot.size() + 1); // bot/... or scripts/...
        if (!writeFile(root + QLatin1Char('/') + relative, readAll(source), error))
            return false;
        ++copied;
    }
    if (copied == 0) {
        if (error)
            *error = QStringLiteral("This Moodify build does not contain the Discord bot.");
        return false;
    }
    if (lockChanged)
        *lockChanged = readAll(lockPath) != oldLock;
    return true;
}

bool BotInstaller::sha256Matches(const QString &path, const QByteArray &expectedHex)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return false;
    return hash.result().toHex() == expectedHex.toLower();
}

bool BotInstaller::removeInstall(const QString &root, QString *error)
{
    bool ok = true;
    for (const QString &dir : {botDir(root), root + QStringLiteral("/scripts"), nodeDir(root)}) {
        if (QFileInfo::exists(dir) && !QDir(dir).removeRecursively())
            ok = false;
    }
    if (!ok && error)
        *error = QStringLiteral("Some files in %1 could not be deleted (is the bot still running?).")
                     .arg(QDir::toNativeSeparators(root));
    return ok;
}

void BotInstaller::fail(const QString &message)
{
    m_busy = false;
    emit finished(false, message);
}

void BotInstaller::succeed(const QString &message)
{
    m_busy = false;
    emit finished(true, message);
}

void BotInstaller::install()
{
    if (m_busy)
        return;
    m_busy = true;
    emit progress(tr("Unpacking the bot..."));
    QString error;
    if (!unpackBundle(installRoot(), &error)) {
        fail(tr("Could not unpack the bot: %1").arg(error));
        return;
    }
    writeToolPaths();
    ensureNode([this] {
        runNpmCi([this] { succeed(tr("Bot installed.")); });
    });
}

void BotInstaller::update()
{
    if (m_busy)
        return;
    m_busy = true;
    stopRunningBot([this] {
        emit progress(tr("Updating the bot..."));
        QString error;
        bool lockChanged = false;
        if (!unpackBundle(installRoot(), &error, &lockChanged)) {
            fail(tr("Could not update the bot: %1").arg(error));
            return;
        }
        writeToolPaths();
        const bool needLibraries =
            lockChanged || !QFileInfo::exists(botDir(installRoot()) + QStringLiteral("/node_modules"));
        ensureNode([this, needLibraries] {
            if (needLibraries)
                runNpmCi([this] { succeed(tr("Bot updated.")); });
            else
                succeed(tr("Bot updated."));
        });
    });
}

void BotInstaller::remove()
{
    if (m_busy)
        return;
    m_busy = true;
    stopRunningBot([this] {
        QString error;
        if (removeInstall(installRoot(), &error))
            succeed(tr("Bot removed, including its token."));
        else
            fail(error);
    });
}

void BotInstaller::writeToolPaths()
{
    // The updater-managed pinned copies (%LOCALAPPDATA%\Moodify\tools, 3.7.1)
    // first, then the ones installed next to Moodify.exe, then Moodify's own
    // lookup: a copy on PATH may be stale.
    const auto pick = [](const QString &name, const std::function<QString()> &fallback) {
        const QString managed = qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Moodify/tools/") + name;
        if (QFileInfo::exists(managed))
            return managed;
        const QString beside = QCoreApplication::applicationDirPath() + QLatin1Char('/') + name;
        return QFileInfo::exists(beside) ? beside : fallback();
    };
    const QString ytDlp = pick(QStringLiteral("yt-dlp.exe"), [] { return YtDlp::findExecutable(); });
    const QString ffmpeg = pick(QStringLiteral("ffmpeg.exe"), [] { return Player::ffmpegExecutable(); });

    QList<QPair<QString, QString>> values;
    if (!ytDlp.isEmpty())
        values.append({QStringLiteral("YTDLP_PATH"), QDir::toNativeSeparators(ytDlp)});
    if (!ffmpeg.isEmpty())
        values.append({QStringLiteral("FFMPEG_PATH"), QDir::toNativeSeparators(ffmpeg)});
    QString error;
    if (!values.isEmpty())
        DiscordBotSetup::writeEnv(botDir(installRoot()), values, &error);
}

void BotInstaller::ensureNode(const std::function<void()> &next)
{
    if (!privateNodeExecutable().isEmpty()) {
        next();
        return;
    }
    const NodeRelease release = nodeRelease();
    QDir().mkpath(nodeDir());
    const QString zipPath = nodeDir() + QStringLiteral("/download.zip");
    auto file = std::make_shared<QFile>(zipPath);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(tr("Could not save Node.js: %1").arg(file->errorString()));
        return;
    }
    emit progress(tr("Getting Node.js..."));
    QNetworkRequest request{QUrl(release.url)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::readyRead, this, [reply, file] { file->write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (total > 0)
            emit progress(tr("Getting Node.js... %1%").arg(received * 100 / total));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, zipPath, release, next] {
        reply->deleteLater();
        file->write(reply->readAll());
        file->close();
        if (reply->error() != QNetworkReply::NoError) {
            QFile::remove(zipPath);
            fail(tr("Could not download Node.js: %1").arg(reply->errorString()));
            return;
        }
        if (!sha256Matches(zipPath, release.sha256)) {
            QFile::remove(zipPath);
            fail(tr("The Node.js download did not match its published checksum, so it was deleted."));
            return;
        }
        emit progress(tr("Unpacking Node.js..."));
        // Windows' own tar reads zip files; paths go as arguments, not a command line.
        auto *tar = new QProcess(this);
        tar->setProcessChannelMode(QProcess::MergedChannels);
        connect(tar, &QProcess::finished, this, [this, tar, zipPath, next](int code, QProcess::ExitStatus status) {
            const QString output = QString::fromLocal8Bit(tar->readAll());
            tar->deleteLater();
            QFile::remove(zipPath);
            if (status != QProcess::NormalExit || code != 0 || privateNodeExecutable().isEmpty()) {
                fail(tr("Could not unpack Node.js: %1").arg(lastLine(output)));
                return;
            }
            // Older pinned versions are no longer used.
            const QString current = nodeRelease().folder;
            for (const QString &entry : QDir(nodeDir()).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                if (entry != current)
                    QDir(nodeDir() + QLatin1Char('/') + entry).removeRecursively();
            }
            next();
        });
        connect(tar, &QProcess::errorOccurred, this, [this, tar](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart)
                return;
            tar->deleteLater();
            fail(tr("Could not unpack Node.js: tar was not found."));
        });
        tar->start(QStringLiteral("tar"), {QStringLiteral("-xf"), zipPath, QStringLiteral("-C"), nodeDir()});
    });
}

void BotInstaller::runNpmCi(const std::function<void()> &next)
{
    const QString node = privateNodeExecutable();
    const QString nodeFolder = QFileInfo(node).absolutePath();
    emit progress(tr("Installing the bot's libraries..."));
    auto *npm = new QProcess(this);
    npm->setWorkingDirectory(botDir());
    npm->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("PATH"),
                       QDir::toNativeSeparators(nodeFolder) + QLatin1Char(';') + environment.value(QStringLiteral("PATH")));
    npm->setProcessEnvironment(environment);
    connect(npm, &QProcess::finished, this, [this, npm, next](int code, QProcess::ExitStatus status) {
        const QString output = QString::fromLocal8Bit(npm->readAll());
        npm->deleteLater();
        if (status != QProcess::NormalExit || code != 0) {
            fail(tr("Installing the bot's libraries failed: %1").arg(lastLine(output)));
            return;
        }
        next();
    });
    connect(npm, &QProcess::errorOccurred, this, [this, npm](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        npm->deleteLater();
        fail(tr("Could not run Node.js: %1").arg(npm->errorString()));
    });
    npm->start(node, {nodeFolder + QStringLiteral("/node_modules/npm/bin/npm-cli.js"), QStringLiteral("ci"),
                      QStringLiteral("--omit=dev"), QStringLiteral("--no-audit"), QStringLiteral("--no-fund")});
}

void BotInstaller::stopRunningBot(const std::function<void()> &next)
{
    const QString script = DiscordBotSetup::startScriptPath(botDir());
    if (!QFileInfo::exists(script)) {
        next();
        return;
    }
    emit progress(tr("Stopping the bot..."));
    auto *stop = new QProcess(this);
    stop->setWorkingDirectory(botDir());
    connect(stop, &QProcess::finished, this, [stop, next] {
        stop->deleteLater();
        next();
    });
    connect(stop, &QProcess::errorOccurred, this, [stop, next](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        stop->deleteLater();
        next();
    });
    stop->start(QStringLiteral("powershell.exe"),
                {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                 QStringLiteral("-File"), script, QStringLiteral("stop")});
}

} // namespace moodify
