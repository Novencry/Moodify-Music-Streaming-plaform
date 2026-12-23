#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QFile;

namespace moodify {

// Checks GitHub Releases for a newer Moodify build and downloads the
// update asset. The release workflow (.github/workflows/release.yml)
// publishes MoodifyUpdater.exe (single-file native updater, preferred)
// and Moodify-Setup.exe (legacy NSIS installer, fallback for installs
// predating the updater) on every v* tag; this service polls the
// "latest release" API endpoint, compares versions (the compile-time
// MOODIFY_VERSION from the CMake project version), and downloads the
// asset to the temp folder for the shell to execute.
class UpdateChecker : public QObject
{
    Q_OBJECT
public:
    explicit UpdateChecker(QNetworkAccessManager *network, QObject *parent = nullptr);

    static QString currentVersion();
    static bool isNewerVersion(const QString &candidate, const QString &current);

    void checkForUpdates(bool requestedByUser = false);
    bool requestedByUser() const { return m_requestedByUser; }
    void downloadUpdate(const QUrl &url);
    void cancelDownload();
    bool isBusy() const { return m_checkReply || m_downloadReply; }

signals:
    void checkStarted();
    // installerBytes is the chosen asset's size from the release,
    // or -1 when the API response carried none.
    void updateAvailable(const QString &version, const QUrl &downloadUrl,
                         qint64 installerBytes);
    void upToDate(const QString &currentVersion);
    void checkFailed(const QString &error);
    void downloadProgress(qint64 received, qint64 total);
    void downloadFinished(const QString &filePath);
    void downloadFailed(const QString &error);

private:
    QString repository() const;
    void onCheckFinished(QNetworkReply *reply);
    void onDownloadFinished(QNetworkReply *reply);

    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_checkReply = nullptr;
    QNetworkReply *m_downloadReply = nullptr;
    QFile *m_downloadFile = nullptr;
    bool m_requestedByUser = false;
};

} // namespace moodify
