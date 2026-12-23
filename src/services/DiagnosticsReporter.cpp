#include "DiagnosticsReporter.h"

#include "LocalLibrary.h"

#include <QAudioDevice>
#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUuid>

namespace moodify {
namespace {

constexpr QLatin1String kInstallIdKey("moodify/diagnostics/installId");
constexpr QLatin1String kCleanExitKey("moodify/diagnostics/cleanExit");
constexpr QLatin1String kEndpointKey("moodify/diagnostics/endpoint");

QString diagnosticsEndpoint()
{
    const QString fromEnv = qEnvironmentVariable("MOODIFY_DIAGNOSTICS_ENDPOINT");
    if (!fromEnv.isEmpty())
        return fromEnv;
    const QString fromSettings = QSettings().value(kEndpointKey).toString();
    if (!fromSettings.isEmpty())
        return fromSettings;
#ifdef MOODIFY_DIAGNOSTICS_URL
    return QStringLiteral(MOODIFY_DIAGNOSTICS_URL);
#else
    return {};
#endif
}

// Log tails can contain local paths (usernames, library locations) and
// signed URLs from client errors: scrub both before anything leaves
// the device. Any path that survives the known-folder replacements is
// redacted wholesale (other drives, UNC shares).
QString scrubLogText(const QString &text)
{
    QString scrubbed = text;
    const auto replaceFolder = [&scrubbed](const QString &folder, const QString &token) {
        if (folder.isEmpty())
            return;
        scrubbed.replace(folder, token);
        scrubbed.replace(QDir::toNativeSeparators(folder), token);
    };
    replaceFolder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation),
                  QStringLiteral("<appdata>"));
    replaceFolder(QDir::homePath(), QStringLiteral("~"));
    static const QRegularExpression urlQuery(
        QStringLiteral(R"((https?://[^\s?'\"]+)\?[^\s'\"]*)"));
    scrubbed.replace(urlQuery, QStringLiteral("\\1"));
    // To the end of the line (or a closing quote), not the first space:
    // folder names like "John Smith" contain spaces.
    static const QRegularExpression drivePath(
        QStringLiteral(R"((?<![A-Za-z0-9])[A-Za-z]:[\\/][^\r\n"']*)"));
    scrubbed.replace(drivePath, QStringLiteral("<path>"));
    static const QRegularExpression uncPath(QStringLiteral(R"(\\\\[^\r\n"']+)"));
    scrubbed.replace(uncPath, QStringLiteral("<path>"));
    return scrubbed;
}

// The vectored crash handler in main.cpp appends one symbolized stack
// per crash to crash-stack.log. Reports flagged crashedLastSession used
// to carry only the (usually crash-free) log tail, leaving the actual
// faulting stack invisible in the filed issue; include the most recent
// crash block so the report says what died.
QString readCrashStackTail(int maxChars)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/crash-stack.log");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    const QString all = QString::fromUtf8(file.readAll());
    const int start = all.lastIndexOf(QStringLiteral("=== Moodify crash"));
    if (start < 0)
        return {};
    QString tail = all.mid(start);
    if (tail.size() > maxChars)
        tail = tail.left(maxChars);
    return tail;
}

QString readLogTail(int maxLines)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/MusicPlayer.log");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    if (lines.size() > maxLines)
        lines = lines.mid(lines.size() - maxLines);
    return scrubLogText(lines.join(QLatin1Char('\n')));
}

} // namespace

DiagnosticsReporter::DiagnosticsReporter(QNetworkAccessManager *network, LocalLibrary *library,
                                         QObject *parent)
    : QObject(parent)
    , m_network(network)
    , m_library(library)
{
    QSettings settings;
    const bool hadInstallId = settings.contains(kInstallIdKey);
    if (!hadInstallId) {
        settings.setValue(kInstallIdKey, QUuid::createUuid().toString(QUuid::WithoutBraces));
    }
    m_crashedLastSession =
        hadInstallId && !settings.value(kCleanExitKey, true).toBool();
    settings.setValue(kCleanExitKey, false);
    settings.sync();
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
            [] {
                QSettings().setValue(kCleanExitKey, true);
                QSettings().sync();
            });

    if (m_crashedLastSession)
        scheduleSend(5000);
    else
        QTimer::singleShot(30000, this, [this] { flushOutbox(); });
}

bool DiagnosticsReporter::crashReportsEnabled()
{
    return QSettings().value(kSendCrashReportsKey, true).toBool();
}

bool DiagnosticsReporter::hasEndpoint()
{
    return !diagnosticsEndpoint().isEmpty();
}

QString DiagnosticsReporter::outboxDirectory() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/diagnostics-outbox");
}

QJsonObject DiagnosticsReporter::collectSnapshot() const
{
    QJsonObject snapshot;
#ifdef MOODIFY_VERSION
    snapshot.insert(QStringLiteral("appVersion"), QString::fromLatin1(MOODIFY_VERSION));
#endif
    snapshot.insert(QStringLiteral("qtVersion"), QString::fromLatin1(qVersion()));
    snapshot.insert(QStringLiteral("os"), QSysInfo::productType());
    snapshot.insert(QStringLiteral("osVersion"), QSysInfo::productVersion());
    snapshot.insert(QStringLiteral("kernelType"), QSysInfo::kernelType());
    snapshot.insert(QStringLiteral("cpuArchitecture"), QSysInfo::currentCpuArchitecture());
    snapshot.insert(QStringLiteral("installId"),
                    QSettings().value(kInstallIdKey).toString());
    snapshot.insert(QStringLiteral("collectedSecs"),
                    QDateTime::currentDateTime().toSecsSinceEpoch());
    snapshot.insert(QStringLiteral("crashedLastSession"), m_crashedLastSession);

    QJsonObject device;
    if (QGuiApplication::primaryScreen()) {
        const QSize size = QGuiApplication::primaryScreen()->size();
        device.insert(QStringLiteral("primaryScreenWidth"), size.width());
        device.insert(QStringLiteral("primaryScreenHeight"), size.height());
    }
    device.insert(QStringLiteral("screens"), QGuiApplication::screens().size());
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    if (!output.isNull())
        device.insert(QStringLiteral("audioOutput"), output.description());
    snapshot.insert(QStringLiteral("device"), device);

    QJsonObject counts;
    if (m_library) {
        counts.insert(QStringLiteral("playlists"), m_library->playlists().size());
        counts.insert(QStringLiteral("likedTracks"), m_library->likedTracks().size());
        counts.insert(QStringLiteral("downloads"), m_library->downloads().size());
        counts.insert(QStringLiteral("podcastSubscriptions"),
                      m_library->podcastSubscriptions().size());
    }
    snapshot.insert(QStringLiteral("counts"), counts);

    QJsonObject settingsSummary;
    settingsSummary.insert(QStringLiteral("offlineOnly"),
                           QSettings().value(QStringLiteral("moodify/offlineOnly"), false).toBool());
    settingsSummary.insert(QStringLiteral("fontScale"),
                           QSettings().value(QStringLiteral("moodify/fontScale"), 1.0).toDouble());
    snapshot.insert(QStringLiteral("settings"), settingsSummary);

    snapshot.insert(QStringLiteral("logTail"), readLogTail(200));

    if (m_crashedLastSession) {
        const QString stack = readCrashStackTail(4000);
        if (!stack.isEmpty())
            snapshot.insert(QStringLiteral("crashStackTail"), scrubLogText(stack));
    }
    return snapshot;
}

void DiagnosticsReporter::scheduleSend(int delayMs)
{
    QTimer::singleShot(delayMs, this, [this] {
        if (crashReportsEnabled())
            queueReport(collectSnapshot());
        flushOutbox();
    });
}

void DiagnosticsReporter::queueReport(const QJsonObject &snapshot)
{
    const QString dir = outboxDirectory();
    QDir().mkpath(dir);
    const QString name = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))
        + QStringLiteral(".json");
    QFile file(dir + QLatin1Char('/') + name);
    if (file.open(QIODevice::WriteOnly))
        file.write(QJsonDocument(snapshot).toJson(QJsonDocument::Compact));

    // Keep at most five queued reports, oldest first out.
    const QStringList files = QDir(dir)
                                  .entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (int i = 0; i + 5 < files.size(); ++i)
        QFile::remove(dir + QLatin1Char('/') + files.at(i));
}

void DiagnosticsReporter::flushOutbox()
{
    const QString dir = outboxDirectory();
    const QStringList files = QDir(dir).entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    if (!crashReportsEnabled()) {
        for (const QString &name : files)
            QFile::remove(dir + QLatin1Char('/') + name);
        return;
    }
    const QString endpoint = diagnosticsEndpoint();
    if (endpoint.isEmpty() || !m_network)
        return;
    for (const QString &name : files) {
        QFile file(dir + QLatin1Char('/') + name);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QByteArray payload = file.readAll();
        file.close();
        const bool isCrashReport = QJsonDocument::fromJson(payload).object()
                                       .value(QStringLiteral("crashedLastSession")).toBool();
        if (!isCrashReport) {
            QFile::remove(file.fileName());
            continue;
        }
        postReport(endpoint, payload, file.fileName());
    }
}

void DiagnosticsReporter::postReport(const QString &endpoint, const QByteArray &payload,
                                     const QString &outboxFile)
{
    QNetworkRequest request{QUrl(endpoint)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
#ifdef MOODIFY_DIAGNOSTICS_TOKEN
    // Shared-secret gate for public shims (worker/): the receiving
    // worker checks this header before filing a GitHub issue.
    request.setRawHeader("Authorization", "Bearer " MOODIFY_DIAGNOSTICS_TOKEN);
#endif
    auto *owned = new QByteArray(payload);
    auto *buffer = new QBuffer(owned);
    QNetworkReply *reply = m_network->post(request, buffer);
    buffer->setParent(reply); // lives exactly as long as the reply
    connect(reply, &QNetworkReply::finished, this, [reply, owned, outboxFile] {
        delete owned;
        const bool ok = reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() / 100 == 2;
        reply->deleteLater();
        if (ok)
            QFile::remove(outboxFile);
    });
}

} // namespace moodify
