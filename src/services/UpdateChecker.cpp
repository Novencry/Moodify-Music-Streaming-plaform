#include "UpdateChecker.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QStandardPaths>

#ifndef MOODIFY_VERSION
#define MOODIFY_VERSION "3.0.9"
#endif

namespace moodify {

UpdateChecker::UpdateChecker(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent)
    , m_net(network)
{
}

QString UpdateChecker::currentVersion()
{
    return QStringLiteral(MOODIFY_VERSION);
}

bool UpdateChecker::isNewerVersion(const QString &candidate, const QString &current)
{
    const auto parts = [](const QString &version) {
        QString text = version.trimmed();
        if (text.startsWith(QLatin1Char('v')) || text.startsWith(QLatin1Char('V')))
            text.remove(0, 1);
        // Keep only the leading dotted-numeric part (drop -beta etc.).
        int end = 0;
        while (end < text.size()
               && (text.at(end).isDigit() || text.at(end) == QLatin1Char('.')))
            ++end;
        text.truncate(end);
        QVector<int> numbers;
        const QStringList pieces = text.split(QLatin1Char('.'));
        for (const QString &piece : pieces)
            numbers.append(piece.toInt());
        while (numbers.size() < 3)
            numbers.append(0);
        return numbers;
    };

    const QVector<int> candidateParts = parts(candidate);
    const QVector<int> currentParts = parts(current);
    for (int i = 0; i < 3; ++i) {
        if (candidateParts.at(i) != currentParts.at(i))
            return candidateParts.at(i) > currentParts.at(i);
    }
    return false;
}

QString UpdateChecker::repository() const
{
    const QString configured =
        QSettings().value(QStringLiteral("moodify/updateRepo")).toString().trimmed();
    return configured.isEmpty()
               ? QStringLiteral("Novencry/Moodify-Music-Streaming-plaform")
               : configured;
}

void UpdateChecker::checkForUpdates(bool requestedByUser)
{
    // A click during the automatic check turns it into a requested one.
    m_requestedByUser = requestedByUser || (m_checkReply && m_requestedByUser);
    if (!m_net || m_checkReply)
        return;

    const QUrl url(QStringLiteral("https://api.github.com/repos/%1/releases/latest")
                       .arg(repository()));
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/%1").arg(currentVersion()));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setTransferTimeout(15000);

    m_checkReply = m_net->get(request);
    connect(m_checkReply, &QNetworkReply::finished, this,
            [this] { onCheckFinished(m_checkReply); });
    emit checkStarted();
}

void UpdateChecker::onCheckFinished(QNetworkReply *reply)
{
    if (m_checkReply == reply)
        m_checkReply = nullptr;
    const QByteArray data = reply->readAll();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        qInfo() << "Update check failed (HTTP" << status << "):" << reply->errorString();
        emit checkFailed(tr("Update check failed (HTTP %1): %2")
                             .arg(status)
                             .arg(QString::fromUtf8(data).left(200)));
        return;
    }

    const QJsonObject root = QJsonDocument::fromJson(data).object();
    QString tag = root.value(QStringLiteral("tag_name")).toString().trimmed();
    if (tag.startsWith(QLatin1Char('v')) || tag.startsWith(QLatin1Char('V')))
        tag.remove(0, 1);
    if (tag.isEmpty()) {
        emit checkFailed(tr("The latest release has no version tag."));
        return;
    }
    if (!isNewerVersion(tag, currentVersion())) {
        qInfo() << "Update check: up to date (v" << currentVersion() << ")";
        emit upToDate(currentVersion());
        return;
    }
    qInfo() << "Update available: v" << tag << "(current v" << currentVersion() << ")";

    // Prefer the single-file updater (MoodifyUpdater.exe); older
    // releases only carry the NSIS installer, which still works as the
    // fallback so an ancient install can step straight to current.
    QUrl downloadUrl;
    qint64 installerBytes = -1;
    const QStringList preferredAssets = {QStringLiteral("MoodifyUpdater.exe"),
                                         QStringLiteral("Moodify-Setup.exe")};
    for (const QString &assetName : preferredAssets) {
        for (const QJsonValue &value : root.value(QStringLiteral("assets")).toArray()) {
            const QJsonObject asset = value.toObject();
            if (asset.value(QStringLiteral("name")).toString() == assetName) {
                downloadUrl = QUrl(asset.value(QStringLiteral("browser_download_url")).toString());
                installerBytes = asset.value(QStringLiteral("size")).toVariant().toLongLong();
                if (installerBytes <= 0)
                    installerBytes = -1;
                break;
            }
        }
        if (!downloadUrl.isEmpty())
            break;
    }
    if (downloadUrl.isEmpty()) {
        emit checkFailed(tr("Moodify %1 has no installer asset.").arg(tag));
        return;
    }
    emit updateAvailable(tag, downloadUrl, installerBytes);
}

void UpdateChecker::downloadUpdate(const QUrl &url)
{
    if (!m_net || m_downloadReply)
        return;

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QString fileName = url.fileName();
    if (fileName.isEmpty())
        fileName = QStringLiteral("MoodifyUpdater.exe");
    const QString path = dir + QLatin1Char('/') + fileName;
    QFile::remove(path);

    m_downloadFile = new QFile(path, this);
    if (!m_downloadFile->open(QIODevice::WriteOnly)) {
        delete m_downloadFile;
        m_downloadFile = nullptr;
        emit downloadFailed(tr("Could not create the update file in %1.").arg(dir));
        return;
    }

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/%1").arg(currentVersion()));
    request.setTransferTimeout(120000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    m_downloadReply = m_net->get(request);
    connect(m_downloadReply, &QNetworkReply::readyRead, this, [this] {
        if (m_downloadFile && m_downloadReply)
            m_downloadFile->write(m_downloadReply->readAll());
    });
    connect(m_downloadReply, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64 total) { emit downloadProgress(received, total); });
    connect(m_downloadReply, &QNetworkReply::finished, this,
            [this] { onDownloadFinished(m_downloadReply); });
}

void UpdateChecker::cancelDownload()
{
    if (m_downloadReply)
        m_downloadReply->abort();
}

void UpdateChecker::onDownloadFinished(QNetworkReply *reply)
{
    if (m_downloadReply == reply)
        m_downloadReply = nullptr;
    const QNetworkReply::NetworkError error = reply->error();
    const QString errorString = reply->errorString();
    reply->deleteLater();

    QString path;
    if (m_downloadFile) {
        path = m_downloadFile->fileName();
        m_downloadFile->close();
        delete m_downloadFile;
        m_downloadFile = nullptr;
    }

    if (error != QNetworkReply::NoError) {
        QFile::remove(path);
        emit downloadFailed(errorString.isEmpty()
                                ? tr("The update download was cancelled.")
                                : tr("Update download failed: %1").arg(errorString));
        return;
    }
    emit downloadFinished(path);
}

} // namespace moodify
