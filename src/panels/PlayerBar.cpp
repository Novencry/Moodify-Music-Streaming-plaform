#include "PlayerBar.h"

#include "AppContext.h"
#include "DiscordRemote.h"
#include "Backend.h"
#include "BarsLoader.h"
#include "CoverWidget.h"
#include "ElideLabel.h"
#include "Navigation.h"
#include "NowPlayingSource.h"
#include "PlayerController.h"
#include "Theme.h"
#include "TogetherDialog.h"
#include "TogetherSession.h"

#include <QAccessible>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QMenu>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>


using namespace moodify;
namespace {

// The bar's height is the sum of its parts (QSS border, margins, play button,
// gap, progress row), so the fixed height can never be smaller than its content.
constexpr int kFrameBorder = 1;
constexpr int kBarMargin = 7;
constexpr int kPlayButtonSize = 40;
constexpr int kIconSize = 20; // the size Theme draws these icons for
constexpr int kProgressRowHeight = 18;
constexpr int kCenterSpacing = 2;
constexpr int kCenterHeight = kPlayButtonSize + kCenterSpacing + kProgressRowHeight;
constexpr int kBarHeight = kCenterHeight + 2 * (kBarMargin + kFrameBorder);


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

PlayerBar::PlayerBar(moodify::AppContext &context, QWidget *parent)
    : QFrame(parent)
    , m_context(context)
{
    setObjectName(QStringLiteral("PlayerBar"));
    setAttribute(Qt::WA_StyledBackground);



    setFixedHeight(kBarHeight);


    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(22);
    shadow->setOffset(0, 4);
    shadow->setColor(QColor(0, 0, 0, 100));
    setGraphicsEffect(shadow);
    m_shadowEffect = shadow;
    shadow->setEnabled(!Theme::minimal());

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(12, kBarMargin, 12, kBarMargin);
    root->setSpacing(14);


    // Inset now-playing pill inside the floating player bar (reference
    // style): darker glass capsule holding cover + title/artist + like.
    auto *left = new QWidget(this);
    left->setObjectName(QStringLiteral("PlayerBarNowPlaying"));
    left->setAttribute(Qt::WA_StyledBackground);
    auto *leftLayout = new QHBoxLayout(left);
    leftLayout->setContentsMargins(4, 4, 12, 4);
    leftLayout->setSpacing(10);

    m_cover = new CoverWidget(m_context, left);
    m_cover->setFixedSize(48, 48);
    m_cover->setCornerRadius(12);
    leftLayout->addWidget(m_cover);

    // Download/resolve indicator (Uiverse bars loader): shown while a
    // status message ("Downloading… 42%", "Finding a YouTube match…")
    // replaces the artist line; animation runs only while visible.
    m_loader = new BarsLoaderWidget(left);
    m_loader->hide();
    leftLayout->addWidget(m_loader);

    auto *textColumn = new QVBoxLayout;
    textColumn->setContentsMargins(0, 0, 0, 0);
    textColumn->setSpacing(2);
    textColumn->addStretch(1);
    m_title = new ElideLabel(left);
    m_title->setFont(Theme::font(13, QFont::DemiBold));
    m_title->setFixedHeight(Theme::scaled(18));
    m_artist = new ElideLabel(left);
    m_artist->setObjectName(QStringLiteral("MutedLabel"));
    m_artist->setFont(Theme::font(11));
    m_artist->setFixedHeight(Theme::scaled(16));
    textColumn->addWidget(m_title);
    textColumn->addWidget(m_artist);
    textColumn->addStretch(1);
    leftLayout->addLayout(textColumn);

    m_like = makeButton(QStringLiteral("heart"), QStringLiteral("Save to Liked Songs"), kIconSize);
    leftLayout->addWidget(m_like);
    leftLayout->addStretch(1); // the heart stays beside the title
    root->addWidget(left, 3);


    auto *center = new QWidget(this);
    auto *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(kCenterSpacing);

    auto *controls = new QHBoxLayout;
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(10);
    controls->addStretch(1);

    m_shuffle = makeButton(QStringLiteral("shuffle"), QStringLiteral("Enable shuffle"), kIconSize);
    m_shuffle->setCheckable(true);
    controls->addWidget(m_shuffle);

    QToolButton *previous = makeButton(QStringLiteral("prev"), QStringLiteral("Previous"), kIconSize);
    controls->addWidget(previous);



    m_playPause = new QPushButton(center);
    m_playPause->setObjectName(QStringLiteral("PlayButton"));
    m_playPause->setFixedSize(kPlayButtonSize, kPlayButtonSize);
    m_playPause->setCursor(Qt::PointingHandCursor);
    m_playPause->setIcon(Theme::icon(QStringLiteral("play"), Theme::playGlyph(), 24));
    m_playPause->setIconSize(QSize(24, 24));
    m_playPause->setAccessibleName(QStringLiteral("Play or pause"));
    
    controls->addWidget(m_playPause);

    QToolButton *next = makeButton(QStringLiteral("next"), QStringLiteral("Next"), kIconSize);
    controls->addWidget(next);

    m_repeat = makeButton(QStringLiteral("repeat"), QStringLiteral("Loop this song"), kIconSize);
    m_repeat->setCheckable(true);
    controls->addWidget(m_repeat);
    controls->addStretch(1);
    centerLayout->addLayout(controls);

    auto *progressRow = new QHBoxLayout;
    progressRow->setContentsMargins(0, 0, 0, 0);
    progressRow->setSpacing(8);
    m_elapsed = new QLabel(QStringLiteral("0:00"), center);
    m_elapsed->setObjectName(QStringLiteral("SmallMuted"));
    m_elapsed->setFixedSize(Theme::scaled(38), kProgressRowHeight);
    m_elapsed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_progress = new QSlider(Qt::Horizontal, center);
    m_progress->setRange(0, 0);
    m_progress->setFixedHeight(kProgressRowHeight);
    m_progress->setCursor(Qt::PointingHandCursor);


    m_progress->setSingleStep(1000);
    m_progress->setPageStep(5000);
    m_progress->installEventFilter(this);
    m_remaining = new QLabel(QStringLiteral("-0:00"), center);
    m_remaining->setObjectName(QStringLiteral("SmallMuted"));
    m_remaining->setFixedSize(Theme::scaled(44), kProgressRowHeight);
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

    QToolButton *nowPlaying = makeButton(QStringLiteral("music"), QStringLiteral("Now playing view"), kIconSize);
    QToolButton *lyrics = makeButton(QStringLiteral("mic"), QStringLiteral("Lyrics"), kIconSize);
    lyrics->setCheckable(true);
    m_lyricsButton = lyrics;
    QToolButton *queue = makeButton(QStringLiteral("queue"), QStringLiteral("Queue"), kIconSize);

    // Shown only while the Discord bot plays a song or playlist for you.
    m_discordButton = makeButton(QStringLiteral("share"), tr("Playing in Discord"), kIconSize);
    m_discordButton->setVisible(false);

    QToolButton *together = makeButton(QStringLiteral("friends"), QStringLiteral("Together session"), kIconSize);
    together->setCheckable(true);
    m_togetherButton = together;

    m_mute = makeButton(QStringLiteral("volume"), QStringLiteral("Mute"), kIconSize);
    m_volume = new QSlider(Qt::Horizontal, right);
    m_volume->setObjectName(QStringLiteral("VolumeSlider"));
    m_volume->setRange(0, 100);
    m_volume->setValue(m_context.playerController.volume());


    m_volume->setFixedWidth(128);
    m_volume->setSingleStep(1);
    m_volume->setPageStep(5);
    m_volume->setCursor(Qt::PointingHandCursor);
    m_volume->installEventFilter(this);
    m_volume->setToolTip(tr("Volume (scroll for fine steps, double-click for 40%)"));

    QToolButton *equalizer = makeButton(QStringLiteral("sliders"), QStringLiteral("Equalizer"), kIconSize);
    equalizer->setCheckable(true);
    m_eqButton = equalizer;

    QToolButton *fullscreen = makeButton(QStringLiteral("fullscreen"), QStringLiteral("Fullscreen"), kIconSize);

    QToolButton *miniPlayer =
        makeButton(QStringLiteral("pip"), QStringLiteral("Mini-player"), kIconSize);
    miniPlayer->setCheckable(true);
    m_miniButton = miniPlayer;

    rightLayout->addWidget(nowPlaying);
    rightLayout->addWidget(lyrics);
    rightLayout->addWidget(queue);
    rightLayout->addWidget(together);
    rightLayout->addWidget(m_discordButton);
    rightLayout->addSpacing(6);
    rightLayout->addWidget(m_mute);
    rightLayout->addWidget(m_volume);
    rightLayout->addWidget(equalizer);
    rightLayout->addWidget(fullscreen);
    rightLayout->addWidget(miniPlayer);
    m_wideOnly = {equalizer, fullscreen, miniPlayer, together};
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
    // Not started here: updateSmoothTimer() (via updatePlayback below and
    // Show/Hide events) runs it only while playing and visible, instead
    // of waking the UI thread 30x/s forever, even in the tray.


    PlayerController *player = &m_context.playerController;
    // During a Discord play the bar shows the bot, not the (paused) local player.
    followNowPlaying(m_context, this,
                     {[this](const Track &track) { updateTrack(track); },
                      [this](bool playing) { updatePlayback(playing); },
                      [this](int positionMs, int durationMs) { updatePositionMs(positionMs, durationMs); }});
    connect(player, &PlayerController::positionChanged, this, [this](int position, int duration) {
        if (!discordPlaying(m_context))
            updatePosition(position, duration);
    });
    connect(player, &PlayerController::likedSongsChanged, this, &PlayerBar::updateLiked);
    connect(player, &PlayerController::shuffleChanged, this, &PlayerBar::updateShuffle);
    connect(player, &PlayerController::repeatChanged, this, &PlayerBar::updateRepeat);
    connect(player, &PlayerController::volumeChanged, this, &PlayerBar::updateVolume);

    m_noticeTimer = new QTimer(this);
    m_noticeTimer->setSingleShot(true);
    connect(m_noticeTimer, &QTimer::timeout, this, &PlayerBar::showStatusLine);
    connect(player, &PlayerController::statusChanged, this, [this](const QString &status) {
        m_status = status;
        m_noticeTimer->stop();
        showStatusLine();
    });
    connect(player, &PlayerController::noticeShown, this, [this](const QString &text) {
        if (text.isEmpty())
            return;
        m_artist->setText(text);
        if (m_loader)
            m_loader->hide();
        m_noticeTimer->start(qBound(5000, int(text.size()) * 60, 12000));
    });

    // While the Discord bot plays for you, these buttons are its remote.
    DiscordRemote *remote = m_context.backend.discordRemote();
    connect(m_playPause, &QPushButton::clicked, this, [player, remote] {
        if (remote && remote->isActive())
            remote->togglePause();
        else
            player->togglePlay();
    });
    connect(previous, &QToolButton::clicked, this, [player, remote] {
        if (remote && remote->isActive())
            remote->previous();
        else
            player->previous();
    });
    connect(next, &QToolButton::clicked, this, [player, remote] {
        if (remote && remote->isActive())
            remote->next();
        else
            player->next();
    });
    if (remote) {
        connect(remote, &DiscordRemote::stateChanged, this, &PlayerBar::updateDiscordRemote);
        connect(m_discordButton, &QToolButton::clicked, this, [this, remote] {
            QMenu menu(this);
            const auto state = remote->state();
            QAction *where = menu.addAction(
                state.guildName.isEmpty() ? tr("Playing in #%1").arg(state.channelName)
                                          : tr("Playing in #%1 (%2)").arg(state.channelName, state.guildName));
            where->setEnabled(false);
            QAction *stopAction = menu.addAction(tr("Stop playing in Discord"));
            if (menu.exec(m_discordButton->mapToGlobal(QPoint(0, 0))) == stopAction)
                remote->stop();
        });
    }
    connect(m_shuffle, &QToolButton::clicked, player, &PlayerController::toggleShuffle);
    connect(m_repeat, &QToolButton::clicked, player, &PlayerController::cycleRepeat);
    connect(m_like, &QToolButton::clicked, player, &PlayerController::toggleLikeCurrent);
    connect(m_togetherButton, &QToolButton::clicked, this, [this] {
        if (!m_togetherDialog)
            m_togetherDialog = new TogetherDialog(m_context.backend.together(), this);
        m_togetherDialog->show();
        m_togetherDialog->raise();
        m_togetherDialog->activateWindow();
    });
    connect(m_context.backend.together(), &TogetherSession::stateChanged, this, [this] {
        setTogetherActive(m_context.backend.together()->isActive());
    });
    setTogetherActive(m_context.backend.together()->isActive());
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
        // The bot cannot seek: the slider goes back to where it plays.
        if (discordPlaying(m_context)) {
            m_targetPositionMs = m_context.backend.discordRemote()->positionMilliseconds();
            m_positionClock.restart();
            smoothTick();
            return;
        }
        m_context.playerController.seekTo(m_progress->value() / 1000);
        m_targetPositionMs = m_progress->value();
        m_positionClock.restart();
    });
    connect(m_progress, &QAbstractSlider::actionTriggered, this, [this](int action) {
        if (m_seeking || action == QAbstractSlider::SliderNoAction
            || action == QAbstractSlider::SliderMove)
            return;
        if (discordPlaying(m_context))
            return;
        const int positionMs = m_progress->sliderPosition();
        m_context.playerController.seekTo(positionMs / 1000);
        m_targetPositionMs = positionMs;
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
            m_context.navigation.openAlbumRequested(m_track.album);
    });
    connect(nowPlaying, &QToolButton::clicked, this, &PlayerBar::nowPlayingToggled);
    connect(lyrics, &QToolButton::clicked, this, &PlayerBar::lyricsRequested);
    connect(queue, &QToolButton::clicked, this, &PlayerBar::queueToggled);
    connect(fullscreen, &QToolButton::clicked, this, &PlayerBar::fullscreenRequested);
    connect(miniPlayer, &QToolButton::clicked, this, &PlayerBar::miniPlayerRequested);
    connect(equalizer, &QToolButton::clicked, this, &PlayerBar::equalizerRequested);

    if (player->hasTrack()) {
        updateTrack(player->currentTrack());
        // Sync position too: a session-restored track (or any state
        // set before this bar connected its slots) would otherwise
        // show 0:00 until the next position emission.
        updatePosition(player->positionSeconds(), player->durationSeconds());
        updatePositionMs(player->positionMilliseconds(), player->durationSeconds() * 1000);
    } else {
        m_title->setText(tr("Nothing playing"));
        m_artist->setText(tr("Pick something from Home or Search"));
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
                                    active ? Theme::green() : barInk(),
                                    kIconSize));
    m_eqButton->setToolTip(active ? QStringLiteral("Equalizer (on)")
                                  : QStringLiteral("Equalizer"));
}

void PlayerBar::setMiniPlayerActive(bool active)
{
    if (!m_miniButton)
        return;
    m_miniButton->setChecked(active);
    m_miniButton->setIcon(Theme::icon(QStringLiteral("pip"),
                                      active ? Theme::green() : barInk(), kIconSize));
    m_miniButton->setToolTip(active ? QStringLiteral("Close mini-player")
                                    : QStringLiteral("Mini-player"));
}

void PlayerBar::setCompact(bool compact)
{
    for (QWidget *widget : std::as_const(m_wideOnly))
        widget->setVisible(!compact);
    m_volume->setFixedWidth(compact ? 72 : 128);
}

void PlayerBar::setLyricsActive(bool active)
{
    if (!m_lyricsButton)
        return;
    m_lyricsButton->setChecked(active);
    m_lyricsButton->setIcon(Theme::icon(QStringLiteral("mic"),
                                        active ? Theme::green() : barInk(),
                                        kIconSize));
    m_lyricsButton->setToolTip(active ? QStringLiteral("Close lyrics")
                                     : QStringLiteral("Lyrics"));
}

void PlayerBar::setTogetherActive(bool active)
{
    if (!m_togetherButton)
        return;
    m_togetherButton->setChecked(active);
    m_togetherButton->setIcon(Theme::icon(QStringLiteral("friends"),
                                          active ? Theme::green() : barInk(),
                                          kIconSize));
    m_togetherButton->setToolTip(active ? QStringLiteral("Together session (active)")
                                        : QStringLiteral("Together session"));
}

QToolButton *PlayerBar::makeButton(const QString &icon, const QString &tooltip, int size)
{
    auto *button = new QToolButton(this);
    button->setObjectName(QStringLiteral("IconButton"));
    // Transport icons sit on the bar surface (the like button lives on
    // the dark inset capsule and is recolored in updateLiked()).
    button->setIcon(Theme::icon(icon, barInk(), size));
    // Registered for recoloring when the bar surface flips between
    // light sanded glass and dark glass (adaptive dark mode).
    button->setProperty("moodifyIcon", icon);
    button->setProperty("moodifyIconSize", size);
    button->setIconSize(QSize(size, size));
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setAccessibleDescription(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedSize(28, 28);
    button->setAutoRaise(true);
    return button;
}

QColor PlayerBar::barInk() const
{
    return Theme::darkMode() ? QColor(255, 255, 255, 225) : QColor(0x26, 0x26, 0x2E);
}

bool PlayerBar::event(QEvent *event)
{
    // The stylesheet is reapplied on every accent/dark-mode change;
    // recolor the transport icons for the new bar surface.
    if (event->type() == QEvent::StyleChange) {
        refreshBarIcons();
        // Without a bar surface the shadow would fall from the text itself.
        m_shadowEffect->setEnabled(!Theme::minimal());
    } else if (event->type() == QEvent::Show)
        updateSmoothTimer();
    else if (event->type() == QEvent::Hide)
        m_smoothTimer->stop();
    return QFrame::event(event);
}

void PlayerBar::updateSmoothTimer()
{
    const bool want = m_playing && isVisible();
    if (want && !m_smoothTimer->isActive())
        m_smoothTimer->start();
    else if (!want && m_smoothTimer->isActive())
        m_smoothTimer->stop();
}

void PlayerBar::refreshBarIcons()
{
    const QColor ink = barInk();
    for (QToolButton *button : findChildren<QToolButton *>()) {
        // Stateful buttons recolor themselves below.
        if (button == m_shuffle || button == m_repeat || button == m_mute
            || button == m_lyricsButton || button == m_eqButton || button == m_like)
            continue;
        const QString name = button->property("moodifyIcon").toString();
        if (name.isEmpty())
            continue;
        button->setIcon(Theme::icon(name, ink,
                                    button->property("moodifyIconSize").toInt()));
    }

    updatePlayback(m_playing);
    PlayerController *player = &m_context.playerController;
    updateShuffle(player->shuffleEnabled());
    updateRepeat(int(player->repeatMode()));
    updateVolume(player->volume(), player->muted());
    updateLiked();
    if (m_lyricsButton)
        setLyricsActive(m_lyricsButton->isChecked());
    if (m_eqButton)
        setEqualizerActive(m_eqButton->isChecked());
}

void PlayerBar::updateDiscordRemote()
{
    DiscordRemote *remote = m_context.backend.discordRemote();
    const bool active = remote && remote->isActive();
    m_discordButton->setVisible(active);
    if (!active)
        return; // followNowPlaying restores the local track
    const auto state = remote->state();
    m_discordButton->setToolTip(state.guildName.isEmpty()
                                    ? tr("Playing in #%1").arg(state.channelName)
                                    : tr("Playing in #%1 (%2)").arg(state.channelName, state.guildName));
}

void PlayerBar::showStatusLine()
{
    if (!m_status.isEmpty())
        m_artist->setText(m_status);
    else if (m_track.title.isEmpty())
        m_artist->setText(tr("Pick something from Home or Search"));
    else
        m_artist->setText(m_track.artist);
    if (m_loader)
        m_loader->setVisible(!m_status.isEmpty());
}

void PlayerBar::updateTrack(const Track &track)
{
    m_track = track;
    m_title->setText(track.title);
    m_artist->setText(track.artist);
    // Screen-reader announcement of the new track (see QAccessible).
    m_title->setAccessibleName(
        tr("Now playing: %1 by %2").arg(track.title, track.artist));
    QAccessibleEvent announceEvent(m_title, QAccessible::NameChanged);
    QAccessible::updateAccessibility(&announceEvent);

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
    m_playPause->setIcon(Theme::icon(playing ? QStringLiteral("pause") : QStringLiteral("play"),
                                     Theme::playGlyph(), 24));
    m_playPause->setToolTip(playing ? QStringLiteral("Pause") : QStringLiteral("Play"));
    // The shadow stays on during playback: it is what makes the glass
    // bar read as floating above the backdrop (Android's floating bars
    // keep their elevation while playing too). The 30 fps progress
    // repaint is confined to the slider/labels by the change guards in
    // smoothTick(), so the effect layer stays cheap enough.
    if (!playing)
        smoothTick(); // final sync to the last reported position
    updateSmoothTimer();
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
    // While paused the smooth timer is stopped; sync the slider/labels
    // directly (e.g. keyboard seek) instead of waiting for the next tick.
    if (!m_playing)
        smoothTick();
}

void PlayerBar::smoothTick()
{
    if (m_seeking || m_durationMs <= 0)
        return;
    qint64 predicted = m_targetPositionMs;
    if (m_playing)
        predicted += m_positionClock.elapsed();
    predicted = qBound<qint64>(0, predicted, m_durationMs);
    // This runs at 30 fps: only touch the slider/labels when the shown
    // value actually changes (paused, or sub-second during play).
    {
        const QSignalBlocker blocker(m_progress);
        if (m_progress->maximum() != int(m_durationMs))
            m_progress->setRange(0, int(m_durationMs));
        if (m_progress->value() != int(predicted))
            m_progress->setValue(int(predicted));
    }
    const int seconds = int(predicted / 1000);
    const qint64 remainingMs = qMax<qint64>(0, m_durationMs - predicted);
    const QString elapsedText = formatDuration(seconds);
    if (m_elapsed->text() != elapsedText)
        m_elapsed->setText(elapsedText);
    const QString remainingText =
        QStringLiteral("-%1").arg(formatDuration(int(remainingMs / 1000)));
    if (m_remaining->text() != remainingText)
        m_remaining->setText(remainingText);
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
        m_context.playerController.setVolume(40);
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
                // Keep receiving moves for the whole drag: without a
                // grab the 15px-tall slider stops getting MouseMove
                // once the cursor leaves its rect, freezing the value
                // mid-drag (volume/seek "stuck" wherever it exited).
                slider->grabMouse();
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
            slider->releaseMouse();
            if (slider == m_progress) {
                m_seeking = false;
                hideScrubBubble();
                m_context.playerController.seekTo(m_progress->value() / 1000);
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
    const bool liked = m_context.playerController.hasTrack()
        && m_context.playerController.isLiked(m_context.playerController.currentTrack());
    m_like->setIcon(Theme::icon(liked ? QStringLiteral("heart-filled") : QStringLiteral("heart"),
                               liked ? Theme::green() : QColor(255, 255, 255, 175), kIconSize));
    m_like->setToolTip(liked ? QStringLiteral("Remove from Liked Songs")
                             : QStringLiteral("Save to Liked Songs"));
}

void PlayerBar::updateShuffle(bool enabled)
{
    m_shuffle->setChecked(enabled);
    m_shuffle->setIcon(Theme::icon(QStringLiteral("shuffle"),
                                   enabled ? Theme::green() : barInk(), kIconSize));
    m_shuffle->setToolTip(enabled ? QStringLiteral("Disable shuffle")
                                  : QStringLiteral("Enable shuffle"));
}

void PlayerBar::updateRepeat(int mode)
{
    m_repeat->setChecked(mode != 0);
    m_repeat->setIcon(Theme::icon(mode == 2 ? QStringLiteral("repeat-one")
                                           : QStringLiteral("repeat"),
                                 mode != 0 ? Theme::green() : barInk(), kIconSize));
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
                               barInk(), kIconSize));
    m_mute->setToolTip(muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
}
