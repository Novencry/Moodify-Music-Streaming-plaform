#include "MiniPlayer.h"
#include "AppContext.h"

#include "Backend.h"
#include "CoverWidget.h"
#include "NowPlayingPanel.h"
#include "Player.h"
#include "PlayerController.h"
#include "Theme.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScreen>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVideoSink>

namespace moodify {
namespace {

constexpr int kWidth = 362;
constexpr int kHeight = 80;
constexpr int kRadius = 24;

} // namespace

MiniPlayer::MiniPlayer(AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    Theme::roundPopup(this, kRadius);
    setFixedSize(kWidth, kHeight);
    setWindowTitle(QStringLiteral("Moodify"));

    auto *rootV = new QVBoxLayout(this);
    rootV->setContentsMargins(8, 6, 4, 6);
    rootV->setSpacing(6);

    // Picture-in-picture video surface, shown only while a music video
    // is active (the pill grows to fit it; see setVideoActive).
    m_videoSurface = new VideoSurfaceWidget(this);
    m_videoSurface->setFixedHeight(186);
    m_videoSurface->hide();
    rootV->addWidget(m_videoSurface);

    auto *root = new QHBoxLayout;
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);
    rootV->addLayout(root);

    m_cover = new CoverWidget(m_context, this);
    m_cover->setFixedSize(56, 56);
    m_cover->setCornerRadius(12);
    root->addWidget(m_cover);

    auto *text = new QVBoxLayout;
    text->setSpacing(1);
    m_title = new QLabel(QStringLiteral("Nothing playing"), this);
    m_title->setFont(Theme::font(13, QFont::DemiBold));
    m_title->setStyleSheet(QStringLiteral("color:#FFFFFF;"));
    m_artist = new QLabel(QStringLiteral("Play a song in Moodify"), this);
    m_artist->setStyleSheet(QStringLiteral("color:rgba(255,255,255,170); font-size:11px;"));
    m_title->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_artist->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    text->addWidget(m_title);
    text->addWidget(m_artist);
    root->addLayout(text, 1);

    PlayerController *player = &m_context.playerController;
    QToolButton *previous = makeButton(QStringLiteral("prev"), QStringLiteral("Previous"));
    root->addWidget(previous);

    m_playPause = new QPushButton(this);
    m_playPause->setObjectName(QStringLiteral("PlayButton"));
    m_playPause->setFixedSize(40, 40);
    m_playPause->setCursor(Qt::PointingHandCursor);
    m_playPause->setIcon(Theme::icon(QStringLiteral("play"), Qt::white, 20));
    m_playPause->setIconSize(QSize(20, 20));
    m_playPause->setToolTip(QStringLiteral("Play/Pause (Space)"));
    root->addWidget(m_playPause);

    QToolButton *next = makeButton(QStringLiteral("next"), QStringLiteral("Next"));
    root->addWidget(next);

    m_videoButton = makeButton(QStringLiteral("video"), QStringLiteral("Music video"));
    m_videoButton->setCheckable(true);
    root->addWidget(m_videoButton);

    QToolButton *restore = makeButton(QStringLiteral("maximize"), QStringLiteral("Open Moodify"));
    root->addWidget(restore);

    QToolButton *close = makeButton(QStringLiteral("close"), QStringLiteral("Close mini-player"));
    root->addWidget(close);

    connect(previous, &QToolButton::clicked, player, &PlayerController::previous);
    connect(m_playPause, &QPushButton::clicked, player, &PlayerController::togglePlay);
    connect(next, &QToolButton::clicked, player, &PlayerController::next);
    connect(restore, &QToolButton::clicked, this, [this] { emit restoreRequested(); });
    connect(close, &QToolButton::clicked, this, [this] {
        emit miniClosed();
        hide();
    });

    connect(m_videoButton, &QToolButton::clicked, this, [this] {
        m_context.playerController.setVideoMode(!m_context.playerController.videoMode());
    });
    connect(player, &PlayerController::videoModeChanged, this,
            [this](bool active) { setVideoActive(active); });

    connect(player, &PlayerController::trackChanged, this, &MiniPlayer::updateTrack);
    connect(player, &PlayerController::playbackStateChanged, this,
            &MiniPlayer::updatePlayback);
    if (player->videoMode())
        setVideoActive(true);
    if (player->hasTrack())
        updateTrack(player->currentTrack());
    updatePlayback(player->isPlaying());

    m_openAnim = new QParallelAnimationGroup(this);
    auto *fade = new QPropertyAnimation(this, "windowOpacity", this);
    fade->setDuration(220);
    fade->setStartValue(0.0);
    fade->setEndValue(1.0);
    fade->setEasingCurve(Theme::easeOutQuint());
    auto *slide = new QPropertyAnimation(this, "pos", this);
    slide->setDuration(220);
    slide->setEasingCurve(Theme::easeOutQuint());
    m_openAnim->addAnimation(fade);
    m_openAnim->addAnimation(slide);
}

QToolButton *MiniPlayer::makeButton(const QString &icon, const QString &tooltip, int size)
{
    auto *button = new QToolButton(this);
    button->setObjectName(QStringLiteral("IconButton"));
    button->setIcon(Theme::icon(icon, QColor(255, 255, 255, 225), size));
    button->setIconSize(QSize(size, size));
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedSize(30, 30);
    button->setAutoRaise(true);
    return button;
}

void MiniPlayer::updateTrack(const Track &track)
{
    m_title->setText(track.title.isEmpty() ? QStringLiteral("Nothing playing") : track.title);
    m_artist->setText(track.artist);
    m_cover->setCover(track.coverKey, track.color1, track.color2);
    setWindowTitle(QStringLiteral("%1 — %2").arg(track.title, track.artist));
}

void MiniPlayer::setVideoActive(bool active)
{
    if (m_videoSurface)
        m_videoSurface->setVisible(active);
    if (m_videoButton) {
        const QSignalBlocker blocker(m_videoButton);
        m_videoButton->setChecked(active);
    }
    if (active && !m_sinkConnected) {
        if (auto *sink = m_context.backend.player()->videoSink()) {
            connect(sink, &QVideoSink::videoFrameChanged, this,
                    [this](const QVideoFrame &frame) {
                        if (m_videoSurface)
                            m_videoSurface->setFrame(frame);
                    });
            m_sinkConnected = true;
        }
    }
    // Grow/shrink the pill around the video surface, anchored at its
    // bottom-right corner so it doesn't jump on screen.
    const QPoint bottomRight = rect().bottomRight() + pos();
    setFixedSize(kWidth, active ? kHeight + 192 : kHeight);
    if (isVisible())
        move(bottomRight - rect().bottomRight());
}

void MiniPlayer::updatePlayback(bool playing)
{
    m_playPause->setIcon(Theme::icon(playing ? QStringLiteral("pause") : QStringLiteral("play"),
                                     Qt::white, 20));
}

void MiniPlayer::placeDefault()
{
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        move(area.right() - kWidth - 22, area.bottom() - height() - 22);
    } else {
        move(24, 24);
    }
    m_hasPlaced = true;
}

void MiniPlayer::showAnimated()
{
    if (!m_hasPlaced)
        placeDefault();
    // Slide up into place from 12 px below, fading in (the TitleBar
    // popover recipe), so opening feels like the glass menus.
    const QPoint target = pos();
    move(target + QPoint(0, 12));
    setWindowOpacity(0.0);
    if (auto *slide = qobject_cast<QPropertyAnimation *>(m_openAnim->animationAt(1))) {
        slide->setStartValue(pos());
        slide->setEndValue(target);
    }
    show();
    raise();
    m_openAnim->start();
}

void MiniPlayer::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // The window is the card: opaque, with its corners masked by roundPopup.
    const QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QLinearGradient fill(card.topLeft(), card.bottomRight());
    fill.setColorAt(0.0, QColor(38, 38, 46));
    fill.setColorAt(1.0, QColor(22, 22, 28));
    painter.setBrush(fill);
    painter.setPen(QPen(QColor(255, 255, 255, 38), 1.0));
    painter.drawRoundedRect(card, kRadius, kRadius);
    QWidget::paintEvent(event);
}

void MiniPlayer::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton
        && !childAt(event->pos())) {
        if (windowHandle())
            windowHandle()->startSystemMove();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void MiniPlayer::mouseDoubleClickEvent(QMouseEvent *event)
{
    Q_UNUSED(event);
    emit restoreRequested();
}

void MiniPlayer::closeEvent(QCloseEvent *event)
{
    // The X button hides (the instance is reused); a real close
    // request from the WM is treated the same way via hide().
    hide();
    event->ignore();
}

} // namespace moodify
