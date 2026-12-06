#include "PlayerBar.h"

#include "CoverWidget.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "Theme.h"

#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>


using namespace moodify;
namespace {


int sliderValueAtPosition(QSlider *slider, const QPoint &pos)
{
    if (slider->maximum() <= slider->minimum())
        return slider->minimum();
    QStyleOptionSlider option;
    option.initFrom(slider);
    option.minimum = slider->minimum();
    option.maximum = slider->maximum();
    option.sliderValue = slider->value();
    option.sliderPosition = slider->value();
    option.orientation = Qt::Horizontal;
    option.rect = slider->rect();
    const QStyle *style = slider->style();
    const QRect groove = style->subControlRect(QStyle::CC_Slider, &option,
                                               QStyle::SC_SliderGroove, slider);
    const QRect handle = style->subControlRect(QStyle::CC_Slider, &option,
                                               QStyle::SC_SliderHandle, slider);
    const int trackLength = qMax(1, groove.width() - handle.width());
    const int x = pos.x() - groove.left() - handle.width() / 2;
    return QStyle::sliderValueFromPosition(slider->minimum(), slider->maximum(), x,
                                           trackLength, false);
}

bool sliderHandleContains(QSlider *slider, const QPoint &pos)
{
    QStyleOptionSlider option;
    option.initFrom(slider);
    option.minimum = slider->minimum();
    option.maximum = slider->maximum();
    option.sliderValue = slider->value();
    option.sliderPosition = slider->value();
    option.orientation = Qt::Horizontal;
    option.rect = slider->rect();
    const QRect handle = slider->style()->subControlRect(
        QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, slider);
    return handle.contains(pos);
}

}

PlayerBar::PlayerBar(QWidget *parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("PlayerBar"));


    setFixedHeight(72);


    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(18);
    shadow->setOffset(0, 3);
    shadow->setColor(QColor(0, 0, 0, 80));
    setGraphicsEffect(shadow);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(12, 8, 12, 8);
    root->setSpacing(14);


    auto *left = new QWidget(this);
    auto *leftLayout = new QHBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(10);

    m_cover = new CoverWidget(left);
    m_cover->setFixedSize(56, 56);
    m_cover->setCornerRadius(6);
    leftLayout->addWidget(m_cover);

    auto *textColumn = new QVBoxLayout;
    textColumn->setContentsMargins(0, 0, 0, 0);
    textColumn->setSpacing(2);
    textColumn->addStretch(1);
    m_title = new QLabel(left);
    m_title->setFont(Theme::font(13, QFont::DemiBold));
    m_title->setFixedHeight(18);
    m_artist = new QLabel(left);
    m_artist->setObjectName(QStringLiteral("MutedLabel"));
    m_artist->setFont(Theme::font(11));
    m_artist->setFixedHeight(16);
    textColumn->addWidget(m_title);
    textColumn->addWidget(m_artist);
    textColumn->addStretch(1);
    leftLayout->addLayout(textColumn, 1);

    m_like = makeButton(QStringLiteral("heart"), QStringLiteral("Save to Liked Songs"), 16);
    leftLayout->addWidget(m_like);
    root->addWidget(left, 3);


    auto *center = new QWidget(this);
    auto *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(2);

    auto *controls = new QHBoxLayout;
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(10);
    controls->addStretch(1);

    m_shuffle = makeButton(QStringLiteral("shuffle"), QStringLiteral("Enable shuffle"), 16);
    m_shuffle->setCheckable(true);
    controls->addWidget(m_shuffle);

    QToolButton *previous = makeButton(QStringLiteral("prev"), QStringLiteral("Previous"), 20);
    controls->addWidget(previous);



    m_playPause = new QPushButton(center);
    m_playPause->setFixedSize(32, 32);
    m_playPause->setCursor(Qt::PointingHandCursor);
    m_playPause->setIcon(Theme::icon(QStringLiteral("play"), Qt::white, 22));
    m_playPause->setIconSize(QSize(22, 22));
    m_playPause->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; border: none; border-radius: 16px; padding: 0; }"
        "QPushButton:hover { background: rgba(255,255,255,28); }"));
    
    controls->addWidget(m_playPause);

    QToolButton *next = makeButton(QStringLiteral("next"), QStringLiteral("Next"), 20);
    controls->addWidget(next);

    m_repeat = makeButton(QStringLiteral("repeat"), QStringLiteral("Loop this song"), 16);
    m_repeat->setCheckable(true);
    controls->addWidget(m_repeat);
    controls->addStretch(1);
    centerLayout->addLayout(controls);

    auto *progressRow = new QHBoxLayout;
    progressRow->setContentsMargins(0, 0, 0, 0);
    progressRow->setSpacing(8);
    m_elapsed = new QLabel(QStringLiteral("0:00"), center);
    m_elapsed->setObjectName(QStringLiteral("SmallMuted"));
    m_elapsed->setFixedSize(38, 16);
    m_elapsed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_progress = new QSlider(Qt::Horizontal, center);
    m_progress->setRange(0, 0);
    m_progress->setFixedHeight(18);
    m_progress->setCursor(Qt::PointingHandCursor);


    m_progress->setSingleStep(1000);
    m_progress->setPageStep(5000);
    m_progress->installEventFilter(this);
    m_remaining = new QLabel(QStringLiteral("-0:00"), center);
    m_remaining->setObjectName(QStringLiteral("SmallMuted"));
    m_remaining->setFixedSize(44, 16);
    progressRow->addWidget(m_elapsed);
    progressRow->addWidget(m_progress, 1);
    progressRow->addWidget(m_remaining);
    centerLayout->addLayout(progressRow);
    root->addWidget(center, 4);


    auto *right = new QWidget(this);
    auto *rightLayout = new QHBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(2);
    rightLayout->addStretch(1);

    QToolButton *nowPlaying = makeButton(QStringLiteral("music"), QStringLiteral("Now playing view"), 17);
    QToolButton *lyrics = makeButton(QStringLiteral("mic"), QStringLiteral("Lyrics"), 17);
    lyrics->setCheckable(true);
    m_lyricsButton = lyrics;
    QToolButton *queue = makeButton(QStringLiteral("queue"), QStringLiteral("Queue"), 17);
    QToolButton *device = makeButton(QStringLiteral("device"), QStringLiteral("Connect to a device"), 17);
    QMenu *deviceMenu = new QMenu(device);
    deviceMenu->addAction(QStringLiteral("This computer"))->setCheckable(true);
    deviceMenu->addAction(QStringLiteral("Living room speaker"));
    deviceMenu->addAction(QStringLiteral("AirPods Pro"));
    device->setMenu(deviceMenu);
    device->setPopupMode(QToolButton::InstantPopup);

    m_mute = makeButton(QStringLiteral("volume"), QStringLiteral("Mute"), 17);
    m_volume = new QSlider(Qt::Horizontal, right);
    m_volume->setObjectName(QStringLiteral("VolumeSlider"));
    m_volume->setRange(0, 100);
    m_volume->setValue(PlayerController::instance()->volume());


    m_volume->setFixedWidth(128);
    m_volume->setSingleStep(1);
    m_volume->setPageStep(5);
    m_volume->setCursor(Qt::PointingHandCursor);
    m_volume->installEventFilter(this);
    m_volume->setToolTip(QStringLiteral("Volume (scroll for fine steps, double-click for 40%)"));

    QToolButton *equalizer = makeButton(QStringLiteral("sliders"), QStringLiteral("Equalizer"), 17);
    equalizer->setCheckable(true);
    m_eqButton = equalizer;

    QToolButton *fullscreen = makeButton(QStringLiteral("fullscreen"), QStringLiteral("Fullscreen"), 17);

    rightLayout->addWidget(nowPlaying);
    rightLayout->addWidget(lyrics);
    rightLayout->addWidget(queue);
    rightLayout->addWidget(device);
    rightLayout->addSpacing(6);
    rightLayout->addWidget(m_mute);
    rightLayout->addWidget(m_volume);
    rightLayout->addWidget(equalizer);
    rightLayout->addWidget(fullscreen);
    root->addWidget(right, 3);


    m_scrubBubble = new QLabel(this);
    m_scrubBubble->setAlignment(Qt::AlignCenter);
    m_scrubBubble->setStyleSheet(QStringLiteral(
        "QLabel { background: rgba(18,18,18,225); color: white; border-radius: 8px;"
        " padding: 3px 8px; font-size: 11px; font-weight: 600; }"));
    m_scrubBubble->hide();



    m_smoothTimer = new QTimer(this);
    m_smoothTimer->setInterval(33);
    connect(m_smoothTimer, &QTimer::timeout, this, &PlayerBar::smoothTick);
    m_smoothTimer->start();


    PlayerController *player = PlayerController::instance();
    connect(player, &PlayerController::trackChanged, this, &PlayerBar::updateTrack);
    connect(player, &PlayerController::playbackStateChanged, this, &PlayerBar::updatePlayback);
    connect(player, &PlayerController::positionChanged, this, &PlayerBar::updatePosition);
    connect(player, &PlayerController::positionMillisecondsChanged, this,
            &PlayerBar::updatePositionMs);
    connect(player, &PlayerController::likedSongsChanged, this, &PlayerBar::updateLiked);
    connect(player, &PlayerController::shuffleChanged, this, &PlayerBar::updateShuffle);
    connect(player, &PlayerController::repeatChanged, this, &PlayerBar::updateRepeat);
    connect(player, &PlayerController::volumeChanged, this, &PlayerBar::updateVolume);
    connect(player, &PlayerController::statusChanged, this, [this](const QString &status) {
        m_artist->setText(status.isEmpty() ? m_track.artist : status);
    });

    connect(m_playPause, &QPushButton::clicked, player, &PlayerController::togglePlay);
    connect(previous, &QToolButton::clicked, player, &PlayerController::previous);
    connect(next, &QToolButton::clicked, player, &PlayerController::next);
    connect(m_shuffle, &QToolButton::clicked, player, &PlayerController::toggleShuffle);
    connect(m_repeat, &QToolButton::clicked, player, &PlayerController::cycleRepeat);
    connect(m_like, &QToolButton::clicked, player, &PlayerController::toggleLikeCurrent);
    connect(m_mute, &QToolButton::clicked, player, &PlayerController::toggleMute);
    connect(m_volume, &QSlider::valueChanged, player, &PlayerController::setVolume);
    connect(m_volume, &QSlider::sliderMoved, this,
            [this](int value) { QToolTip::showText(QCursor::pos(), QStringLiteral("%1%").arg(value), m_volume); });

    connect(m_progress, &QSlider::sliderPressed, this, [this] {
        m_seeking = true;
        updateScrubBubble(m_progress->value());
    });
    connect(m_progress, &QSlider::sliderReleased, this, [this] {
        m_seeking = false;
        hideScrubBubble();
        PlayerController::instance()->seekTo(m_progress->value() / 1000);
        m_targetPositionMs = m_progress->value();
        m_positionClock.restart();
    });
    connect(m_progress, &QSlider::valueChanged, this, [this](int value) {
        if (!m_seeking)
            return;
        m_elapsed->setText(formatDuration(value / 1000));
        m_remaining->setText(QStringLiteral("-%1")
                                 .arg(formatDuration(qMax(0, m_track.durationSec - value / 1000))));
        updateScrubBubble(value);
    });

    connect(m_cover, &CoverWidget::clicked, this, [this] {
        if (!m_track.album.isEmpty())
            Navigation::instance()->openAlbumRequested(m_track.album);
    });
    connect(nowPlaying, &QToolButton::clicked, this, &PlayerBar::nowPlayingToggled);
    connect(lyrics, &QToolButton::clicked, this, &PlayerBar::lyricsRequested);
    connect(queue, &QToolButton::clicked, this, &PlayerBar::queueToggled);
    connect(fullscreen, &QToolButton::clicked, this, &PlayerBar::fullscreenRequested);
    connect(equalizer, &QToolButton::clicked, this, &PlayerBar::equalizerRequested);

    if (player->hasTrack()) {
        updateTrack(player->currentTrack());
    } else {
        m_title->setText(QStringLiteral("Nothing playing"));
        m_artist->setText(QStringLiteral("Pick something from Home or Search"));
    }
    updatePlayback(player->isPlaying());
    updateLiked();
    updateShuffle(player->shuffleEnabled());
    updateRepeat(int(player->repeatMode()));
    updateVolume(player->volume(), player->muted());
}

void PlayerBar::setEqualizerActive(bool active)
{
    if (!m_eqButton)
        return;
    m_eqButton->setChecked(active);
    m_eqButton->setIcon(Theme::icon(QStringLiteral("sliders"),
                                    active ? Theme::green() : QColor(255, 255, 255, 205),
                                    17));
    m_eqButton->setToolTip(active ? QStringLiteral("Equalizer (on)")
                                  : QStringLiteral("Equalizer"));
}

void PlayerBar::setLyricsActive(bool active)
{
    if (!m_lyricsButton)
        return;
    m_lyricsButton->setChecked(active);
    m_lyricsButton->setIcon(Theme::icon(QStringLiteral("mic"),
                                        active ? Theme::green() : QColor(255, 255, 255, 205),
                                        17));
    m_lyricsButton->setToolTip(active ? QStringLiteral("Close lyrics")
                                     : QStringLiteral("Lyrics"));
}

QToolButton *PlayerBar::makeButton(const QString &icon, const QString &tooltip, int size)
{
    auto *button = new QToolButton(this);
    button->setObjectName(QStringLiteral("IconButton"));
    button->setIcon(Theme::icon(icon, QColor(255, 255, 255, 205), size));
    button->setIconSize(QSize(size, size));
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedSize(28, 28);
    button->setAutoRaise(true);
    return button;
}

void PlayerBar::updateTrack(const Track &track)
{
    m_track = track;
    m_title->setText(track.title);
    m_artist->setText(track.artist);
    m_cover->setCover(track.coverKey, track.color1, track.color2);
    m_targetPositionMs = 0;
    m_durationMs = qint64(track.durationSec) * 1000;
    m_positionClock.restart();
    hideScrubBubble();
    {
        const QSignalBlocker blocker(m_progress);
        m_progress->setRange(0, int(qMax<qint64>(1, m_durationMs)));
        m_progress->setValue(0);
    }
    m_elapsed->setText(QStringLiteral("0:00"));
    m_remaining->setText(QStringLiteral("-%1").arg(formatDuration(track.durationSec)));
    updateLiked();
}

void PlayerBar::updatePlayback(bool playing)
{
    m_playing = playing;
    m_playPause->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; border: none; border-radius: 16px; padding: 0; }"
        "QPushButton:hover { background: rgba(255,255,255,28); }"));
    m_playPause->setIcon(Theme::icon(playing ? QStringLiteral("pause") : QStringLiteral("play"),
                                     Qt::white, 22));
    m_playPause->setToolTip(playing ? QStringLiteral("Pause") : QStringLiteral("Play"));
}

void PlayerBar::updatePosition(int position, int duration)
{

    m_targetPositionMs = qint64(position) * 1000;
    if (duration > 0)
        m_durationMs = qint64(duration) * 1000;
    m_positionClock.restart();
}

void PlayerBar::updatePositionMs(int positionMs, int durationMs)
{
    m_targetPositionMs = positionMs;
    if (durationMs > 0)
        m_durationMs = durationMs;
    m_positionClock.restart();
    if (m_seeking)
        return;
    const QSignalBlocker blocker(m_progress);
    m_progress->setRange(0, int(qMax<qint64>(1, m_durationMs)));
}

void PlayerBar::smoothTick()
{
    if (m_seeking || m_durationMs <= 0)
        return;
    qint64 predicted = m_targetPositionMs;
    if (m_playing)
        predicted += m_positionClock.elapsed();
    predicted = qBound<qint64>(0, predicted, m_durationMs);
    {
        const QSignalBlocker blocker(m_progress);
        if (m_progress->maximum() != int(m_durationMs))
            m_progress->setRange(0, int(m_durationMs));
        m_progress->setValue(int(predicted));
    }
    const int seconds = int(predicted / 1000);
    const qint64 remainingMs = qMax<qint64>(0, m_durationMs - predicted);
    m_elapsed->setText(formatDuration(seconds));
    m_remaining->setText(QStringLiteral("-%1").arg(formatDuration(int(remainingMs / 1000))));
}

void PlayerBar::updateScrubBubble(int valueMs)
{
    if (!m_scrubBubble || !m_progress)
        return;
    m_scrubBubble->setText(formatDuration(valueMs / 1000));
    m_scrubBubble->adjustSize();

    QStyleOptionSlider option;
    option.initFrom(m_progress);
    option.minimum = 0;
    option.maximum = m_progress->maximum();
    option.sliderValue = m_progress->value();
    option.sliderPosition = m_progress->value();
    option.orientation = Qt::Horizontal;
    option.rect = m_progress->rect();
    const QRect handle = m_progress->style()->subControlRect(
        QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, m_progress);
    const QPoint center = m_progress->mapTo(this, handle.center());
    const int x = qBound(2, center.x() - m_scrubBubble->width() / 2,
                         qMax(2, width() - m_scrubBubble->width() - 2));
    const int y = qMax(2, m_progress->mapTo(this, QPoint(0, 0)).y()
                              - m_scrubBubble->height() - 4);
    m_scrubBubble->move(x, y);
    m_scrubBubble->show();
    m_scrubBubble->raise();
}

void PlayerBar::hideScrubBubble()
{
    if (m_scrubBubble)
        m_scrubBubble->hide();
}

bool PlayerBar::eventFilter(QObject *watched, QEvent *event)
{

    if (watched == m_volume && event->type() == QEvent::MouseButtonDblClick) {
        PlayerController::instance()->setVolume(40);
        return true;
    }




    auto *slider = qobject_cast<QSlider *>(watched);
    if (slider && (slider == m_progress || slider == m_volume)) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton
                && !sliderHandleContains(slider, mouse->pos())) {
                m_clickScrubSlider = slider;
                if (slider == m_progress)
                    m_seeking = true;
                slider->setValue(sliderValueAtPosition(slider, mouse->pos()));
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_clickScrubSlider == slider) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->buttons() & Qt::LeftButton) {
                slider->setValue(sliderValueAtPosition(slider, mouse->pos()));
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease
                   && m_clickScrubSlider == slider) {
            m_clickScrubSlider = nullptr;
            if (slider == m_progress) {
                m_seeking = false;
                hideScrubBubble();
                PlayerController::instance()->seekTo(m_progress->value() / 1000);
                m_targetPositionMs = m_progress->value();
                m_positionClock.restart();
            }
            return true;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void PlayerBar::updateLiked()
{
    const bool liked = PlayerController::instance()->hasTrack()
        && PlayerController::instance()->isLiked(PlayerController::instance()->currentTrack());
    m_like->setIcon(Theme::icon(liked ? QStringLiteral("heart-filled") : QStringLiteral("heart"),
                               liked ? Theme::green() : QColor(255, 255, 255, 175), 16));
    m_like->setToolTip(liked ? QStringLiteral("Remove from Liked Songs")
                             : QStringLiteral("Save to Liked Songs"));
}

void PlayerBar::updateShuffle(bool enabled)
{
    m_shuffle->setChecked(enabled);
    m_shuffle->setIcon(Theme::icon(QStringLiteral("shuffle"),
                                   enabled ? Theme::green() : QColor(255, 255, 255, 165), 16));
    m_shuffle->setToolTip(enabled ? QStringLiteral("Disable shuffle")
                                  : QStringLiteral("Enable shuffle"));
}

void PlayerBar::updateRepeat(int mode)
{
    m_repeat->setChecked(mode != 0);
    m_repeat->setIcon(Theme::icon(mode == 2 ? QStringLiteral("repeat-one")
                                           : QStringLiteral("repeat"),
                                 mode != 0 ? Theme::green() : QColor(255, 255, 255, 165), 16));
    m_repeat->setToolTip(mode == 0 ? QStringLiteral("Loop this song")
                                  : mode == 1 ? QStringLiteral("Repeat all")
                                              : QStringLiteral("Repeat one"));
}

void PlayerBar::updateVolume(int volume, bool muted)
{
    const QSignalBlocker blocker(m_volume);
    m_volume->setValue(volume);
    m_mute->setIcon(Theme::icon(muted || volume == 0 ? QStringLiteral("mute")
                                                    : QStringLiteral("volume"),
                               QColor(255, 255, 255, 190), 17));
    m_mute->setToolTip(muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
}
