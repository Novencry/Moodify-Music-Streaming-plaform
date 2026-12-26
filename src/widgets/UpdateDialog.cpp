#include "UpdateDialog.h"

#include "Theme.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QVBoxLayout>

namespace moodify {
namespace {

QPushButton *makeButton(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(objectName);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedHeight(36);
    button->setMinimumWidth(96);
    return button;
}

} // namespace

UpdateDialog::UpdateDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Moodify update"));
    setModal(true);
    setWindowFlag(Qt::FramelessWindowHint);
    // The card is the whole window: an opaque window masked to the card's
    // rounded corners (a translucent window repaints unreliably).
    Theme::roundPopup(this, Theme::kModalCardRadius);
    // Width is fixed (the card); height follows the content of the
    // current state via present()/adjustSize().
    setFixedWidth(420);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("ModalCard"));
    card->setAttribute(Qt::WA_StyledBackground);

    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(22, 20, 22, 20);
    layout->setSpacing(12);

    m_title = new QLabel(card);
    m_title->setFont(Theme::font(17, QFont::DemiBold));
    layout->addWidget(m_title);

    m_message = new QLabel(card);
    m_message->setWordWrap(true);
    // Fixed width (dialog 420 - card margins 44) so the
    // wrapped label's height hint is correct at adjustSize() time in
    // every state; without it the text was clipped by the card bottom.
    m_message->setFixedWidth(376);
    m_message->setObjectName(QStringLiteral("MutedLabel"));
    layout->addWidget(m_message);

    m_progressWidget = new QWidget(card);
    auto *progressLayout = new QVBoxLayout(m_progressWidget);
    progressLayout->setContentsMargins(0, 0, 0, 0);
    progressLayout->setSpacing(6);
    m_progress = new QProgressBar(m_progressWidget);
    m_progress->setFixedHeight(Theme::minimal() ? 4 : 12);
    m_progress->setTextVisible(false);
    if (!Theme::minimal())
        m_progress->setStyleSheet(QStringLiteral(
                                  "QProgressBar { background: rgba(255, 255, 255, 18);"
                                  " border: 1px solid rgba(255, 255, 255, 36);"
                                  " border-radius: 6px; }"
                                  "QProgressBar::chunk { background-color: %1;"
                                  " border-radius: 5px; }")
                                  .arg(Theme::accent().name()));
    m_progressStatus = new QLabel(m_progressWidget);
    m_progressStatus->setObjectName(QStringLiteral("MutedLabel"));
    progressLayout->addWidget(m_progress);
    progressLayout->addWidget(m_progressStatus);
    m_progressWidget->setVisible(false);
    layout->addWidget(m_progressWidget);

    m_laterButton = makeButton(tr("Later"), QStringLiteral("ModalCancel"), card);
    // "&&" is a literal ampersand in button text; a lone "&" would be
    // eaten as an accelerator mnemonic and render as "_install".
    m_downloadButton =
        makeButton(tr("Download && install"), QStringLiteral("ModalPrimary"), card);
    m_cancelButton = makeButton(tr("Cancel"), QStringLiteral("ModalCancel"), card);
    m_installButton =
        makeButton(tr("Restart && install"), QStringLiteral("ModalPrimary"), card);
    m_retryButton = makeButton(tr("Retry download"), QStringLiteral("ModalPrimary"), card);
    m_closeButton = makeButton(tr("Close"), QStringLiteral("ModalCancel"), card);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    buttons->addWidget(m_laterButton);
    buttons->addWidget(m_downloadButton);
    buttons->addWidget(m_cancelButton);
    buttons->addWidget(m_installButton);
    buttons->addWidget(m_retryButton);
    buttons->addWidget(m_closeButton);
    layout->addLayout(buttons);

    root->addWidget(card);

    connect(m_laterButton, &QPushButton::clicked, this, [this] { close(); });
    connect(m_closeButton, &QPushButton::clicked, this, [this] { close(); });
    connect(m_downloadButton, &QPushButton::clicked, this, [this] {
        m_state = State::Downloading;
        emit downloadRequested();
    });
    connect(m_retryButton, &QPushButton::clicked, this, [this] {
        m_state = State::Downloading;
        emit downloadRequested();
    });
    connect(m_cancelButton, &QPushButton::clicked, this, [this] {
        emit downloadCancelRequested();
        // The owner aborts the download; close ourselves either way so
        // Esc/Cancel never leave a stuck dialog behind.
        if (m_state == State::Downloading)
            QDialog::reject();
    });
    connect(m_installButton, &QPushButton::clicked, this, [this] {
        emit installRequested();
    });

    m_fadeAnim = new QPropertyAnimation(this, "windowOpacity", this);
    m_fadeAnim->setDuration(210);
    m_fadeAnim->setStartValue(0.0);
    m_fadeAnim->setEndValue(1.0);
    m_fadeAnim->setEasingCurve(Theme::easeOutQuint());

    refreshButtons();
}

void UpdateDialog::showAvailable(const QString &version, const QString &currentVersion,
                                 qint64 installerBytes)
{
    m_state = State::Available;
    m_canRetry = true;
    m_title->setText(tr("Update available"));
    const QString available =
        installerBytes > 0
            ? tr("Moodify %1 is available (you have %2). The installer is about %3.")
                  .arg(version, currentVersion, formatBytes(installerBytes))
            : tr("Moodify %1 is available (you have %2).").arg(version, currentVersion);
    m_message->setText(
        available + QStringLiteral("\n\n")
        + tr("Download the installer now. When you restart to install, Moodify "
             "will close and playback will stop, then the installer opens."));
    m_progressWidget->setVisible(false);
    refreshButtons();
    present();
    m_downloadButton->setFocus();
}

void UpdateDialog::showDownloading()
{
    m_state = State::Downloading;
    m_title->setText(tr("Downloading update"));
    m_message->setText(tr("Please wait while the installer downloads. You can "
                          "cancel and keep using Moodify."));
    m_progressWidget->setVisible(true);
    m_progress->setMaximum(0); // indeterminate until the total is known
    m_progress->setValue(0);
    m_progressStatus->setText(tr("Starting download…"));
    refreshButtons();
    present();
    m_cancelButton->setFocus();
}

void UpdateDialog::setDownloadProgress(qint64 received, qint64 total)
{
    if (m_state != State::Downloading)
        return;
    if (total > 0) {
        // Per-mille keeps the bar moving on small downloads too.
        m_progress->setMaximum(1000);
        m_progress->setValue(total > 0 ? int(received * 1000 / total) : 0);
        m_progressStatus->setText(
            tr("%1 of %2 (%3%)")
                .arg(formatBytes(received), formatBytes(total))
                .arg(total > 0 ? int(received * 100 / total) : 0));
    } else {
        m_progress->setMaximum(0);
        m_progressStatus->setText(tr("%1 downloaded").arg(formatBytes(received)));
    }
}

void UpdateDialog::showReadyToInstall(const QString &version)
{
    m_state = State::ReadyToInstall;
    m_title->setText(tr("Ready to install"));
    m_message->setText(
        tr("Moodify %1 is downloaded and ready to install.\n\n"
           "Restarting closes Moodify (playback stops) and launches the "
           "installer. Your library, playlists and settings stay on this "
           "device.")
            .arg(version));
    m_progressWidget->setVisible(false);
    refreshButtons();
    present();
    m_installButton->setFocus();
}

void UpdateDialog::showFailed(const QString &error)
{
    m_state = State::Failed;
    m_title->setText(tr("Update failed"));
    m_message->setText(error);
    m_progressWidget->setVisible(false);
    refreshButtons();
    present();
    (m_canRetry ? m_retryButton : m_closeButton)->setFocus();
}

void UpdateDialog::showInstalling()
{
    m_state = State::Installing;
    m_title->setText(tr("Installing update"));
    m_message->setText(
        tr("Closing Moodify and launching the installer…"));
    m_progressWidget->setVisible(true);
    m_progress->setMaximum(0);
    m_progressStatus->setText(QString());
    refreshButtons();
    present();
}

void UpdateDialog::refreshButtons()
{
    m_laterButton->setVisible(m_state == State::Available
                              || m_state == State::ReadyToInstall);
    m_downloadButton->setVisible(m_state == State::Available);
    m_cancelButton->setVisible(m_state == State::Downloading);
    m_installButton->setVisible(m_state == State::ReadyToInstall);
    m_retryButton->setVisible(m_state == State::Failed && m_canRetry);
    m_closeButton->setVisible(m_state == State::Failed);
}

void UpdateDialog::present()
{
    if (layout())
        layout()->activate();
    adjustSize();
    if (parentWidget()) {
        // Center on the parent *window's screen geometry* (move()
        // takes screen coordinates; the parent widget's local rect
        // center landed dialogs at the top-left, half off-screen).
        // Clamp into the visible screen area so the card can never
        // be clipped at an edge.
        const QRect windowRect = parentWidget()->window()->frameGeometry();
        QPoint pos = windowRect.center() - rect().center();
        if (QScreen *screen = QGuiApplication::screenAt(pos)) {
            const QRect avail = screen->availableGeometry();
            pos.setX(qBound(avail.left() + 8, pos.x(), avail.right() - width() - 8));
            pos.setY(qBound(avail.top() + 8, pos.y(), avail.bottom() - height() - 8));
        }
        move(pos);
    }
    if (!isVisible())
        show();
    else
        activateWindow();
}

QString UpdateDialog::formatBytes(qint64 bytes)
{
    if (bytes < 1024)
        return tr("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return tr("%1 KB").arg(QString::number(bytes / 1024.0, 'f', 1));
    return tr("%1 MB").arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1));
}

void UpdateDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    setWindowOpacity(0.0);
    if (m_fadeAnim)
        m_fadeAnim->start();
}

void UpdateDialog::reject()
{
    // Esc: act like the visible button of the current state.
    if (m_state == State::Downloading) {
        emit downloadCancelRequested();
        QDialog::reject();
        return;
    }
    if (m_state == State::Installing)
        return; // already closing to launch the installer
    QDialog::reject();
}

} // namespace moodify
