#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QProgressBar;
class QPushButton;
class QPropertyAnimation;

namespace moodify {

// Themed confirmation UI for the in-app updater, in the same frosted-card
// style as ModalDialog (replacing the plain QMessageBox/QProgressDialog
// prompts it used before). One dialog walks the whole flow:
//
//   Available  -> "Moodify X is available …"      [Later] [Download & install]
//   Downloading-> progress bar + byte counts      [Cancel]
//   Ready      -> "restarting closes Moodify…"    [Later] [Restart & install]
//   Failed     -> error text                      [Close] [Retry download]
//
// The dialog only emits intents; MainWindow owns the UpdateChecker and
// decides what each intent does (including stopping playback and the
// bundled ffmpeg/yt-dlp helpers before launching the installer, so setup
// never races a locked file).
class UpdateDialog : public QDialog
{
    Q_OBJECT
public:
    enum class State { Available, Downloading, ReadyToInstall, Failed, Installing };

    explicit UpdateDialog(QWidget *parent = nullptr);

    void showAvailable(const QString &version, const QString &currentVersion,
                       qint64 installerBytes = -1);
    void showDownloading();
    void setDownloadProgress(qint64 received, qint64 total);
    void showReadyToInstall(const QString &version);
    void showFailed(const QString &error);
    // Terminal state while MainWindow stops playback/helpers and launches
    // the installer: no buttons, Esc ignored.
    void showInstalling();

    State state() const { return m_state; }

signals:
    // Available/Failed: start (or retry) the installer download.
    void downloadRequested();
    // Downloading: Cancel button or Esc — abort the download and close.
    void downloadCancelRequested();
    // Ready: stop playback/helpers, launch the installer, quit the app.
    void installRequested();

protected:
    void showEvent(QShowEvent *event) override;
    void reject() override;

private:
    void refreshButtons();
    void present();
    static QString formatBytes(qint64 bytes);

    State m_state = State::Available;
    bool m_canRetry = false;

    QLabel *m_title = nullptr;
    QLabel *m_message = nullptr;
    QWidget *m_progressWidget = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_progressStatus = nullptr;

    QPushButton *m_laterButton = nullptr;
    QPushButton *m_downloadButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QPushButton *m_installButton = nullptr;
    QPushButton *m_retryButton = nullptr;
    QPushButton *m_closeButton = nullptr;

    QPropertyAnimation *m_fadeAnim = nullptr;
};

} // namespace moodify
