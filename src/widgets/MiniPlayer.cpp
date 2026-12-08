#include "MiniPlayer.h"

#include "CoverWidget.h"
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

namespace moodify {
namespace {

constexpr int kWidth = 372;
constexpr int kHeight = 92;

} // namespace

MiniPlayer::MiniPlayer(QWidget *parent)
    : QWidget(parent)
{
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedSize(kWidth, kHeight);
    setWindowTitle(QStringLiteral("Moodify"));

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(14, 12, 10, 12);
    root->setSpacing(10);

    m_cover = new CoverWidget(this);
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

    PlayerController *player = PlayerController::instance();
    QToolButton *previous = makeButton(QStringLiteral("prev"), QStringLiteral("Previous"));
    root->addWidget(previous);

    m_playPause = new QPushButton(this);
    m_playPause->setObjectName(QStringLiteral("PlayButton"));
    m_playPause->setFixedSize(38, 38);
    m_playPause->setCursor(Qt::PointingHandCursor);
    m_playPause->setIcon(Theme::icon(QStringLiteral("play"), Qt::white, 20));
    m_playPause->setIconSize(QSize(20, 20));
    m_playPause->setToolTip(QStringLiteral("Play/Pause (Space)"));
    root->addWidget(m_playPause);

    QToolButton *next = makeButton(QStringLiteral("next"), QStringLiteral("Next"));
    root->addWidget(next);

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

    connect(player, &PlayerController::trackChanged, this, &MiniPlayer::updateTrack);
    connect(player, &PlayerController::playbackStateChanged, this,
            &MiniPlayer::updatePlayback);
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

void MiniPlayer::updatePlayback(bool playing)
{
    m_playPause->setIcon(Theme::icon(playing ? QStringLiteral("pause") : QStringLiteral("play"),
                                     Qt::white, 20));
}

void MiniPlayer::placeDefault()
{
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        move(area.right() - kWidth - 16, area.bottom() - kHeight - 16);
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
    // Soft shadow: a few expanding translucent rounded rects under the
    // card (an effects-based shadow renders black outside the shape).
    const QRectF card(6, 6, kWidth - 12, kHeight - 12);
    for (int i = 5; i >= 1; --i) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 10 + (5 - i) * 8));
        painter.drawRoundedRect(card.adjusted(-i, -i, i, i), 24 + i, 24 + i);
    }
    QLinearGradient fill(card.topLeft(), card.bottomRight());
    fill.setColorAt(0.0, QColor(38, 38, 46, 242));
    fill.setColorAt(1.0, QColor(22, 22, 28, 242));
    painter.setBrush(fill);
    painter.setPen(QPen(QColor(255, 255, 255, 38), 1.0));
    painter.drawRoundedRect(card, 24, 24);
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
