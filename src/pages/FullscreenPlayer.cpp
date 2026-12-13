#include "FullscreenPlayer.h"
#include "AppContext.h"
#include "Backend.h"
#include "DiscordRemote.h"
#include "NowPlayingSource.h"

#include "ArtworkCache.h"
#include "CoverWidget.h"
#include "LyricsPage.h"
#include "PlayerController.h"
#include "Theme.h"

#include <QAbstractScrollArea>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QMouseEvent>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>
#include <QVBoxLayout>


using namespace moodify;
namespace {

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef WIN32_LEAN_AND_MEAN
#undef NOMINMAX

// While fullscreen is up, keep the display awake (inhibits the
// Windows display/idle timeout); released on hide/destruction.
void setThreadDisplayAwake(bool awake)
{
    SetThreadExecutionState(awake ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED)
                                  : ES_CONTINUOUS);
}
#else
void setThreadDisplayAwake(bool) {}
#endif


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


static const char *kTransportSliderStyle = R"(
QSlider { background: transparent; }
QSlider::groove:horizontal { height: 4px; background: rgba(255,255,255,55); border-radius: 2px; }
QSlider::sub-page:horizontal { background: rgba(255,255,255,225); border-radius: 2px; }
QSlider::handle:horizontal { background: #FFFFFF; border: none; width: 10px; margin: -4px 0; border-radius: 5px; }
QSlider::handle:horizontal:hover { background: #FFFFFF; }
)";

FullscreenPlayer::FullscreenPlayer(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    setFocusPolicy(Qt::StrongFocus);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(36, 14, 36, 26);
    root->setSpacing(0);


    auto *top = new QHBoxLayout;
    top->setSpacing(4);
    QToolButton *close = makeTopButton(QStringLiteral("close"),
                                      QStringLiteral("Exit fullscreen view"));
    QToolButton *minimize = makeTopButton(QStringLiteral("minimize"),
                                         QStringLiteral("Minimize"));
    QToolButton *expand = makeTopButton(QStringLiteral("fullscreen"),
                                       QStringLiteral("Toggle fullscreen"));
    top->addWidget(close);
    top->addWidget(minimize);
    top->addWidget(expand);
    top->addStretch(1);
    auto *brand = new QLabel(QStringLiteral("Moodify"), this);
    brand->setFont(Theme::font(12, QFont::DemiBold));
    brand->setAlignment(Qt::AlignCenter);
    brand->setStyleSheet(QStringLiteral("color:rgba(255,255,255,190);"));
    top->addWidget(brand);
    top->addStretch(1);
    top->addSpacing(3 * 32 + 2 * 4);
    root->addLayout(top);


    auto *content = new QHBoxLayout;
    content->setSpacing(24);

    auto *music = new QWidget(this);
    auto *column = new QVBoxLayout(music);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    column->addStretch(1);

    m_cover = new CoverWidget(m_context, music);
    m_cover->setCornerRadius(16);
    m_cover->setFixedSize(300, 300);
    auto *coverShadow = new QGraphicsDropShadowEffect(m_cover);
    coverShadow->setBlurRadius(48);
    coverShadow->setOffset(0, 10);
    coverShadow->setColor(QColor(0, 0, 0, 150));
    m_cover->setGraphicsEffect(coverShadow);
    m_coverShadow = coverShadow;
    column->addWidget(m_cover, 0, Qt::AlignHCenter);
    column->addSpacing(32);

    // NOTE: font-size must live in the stylesheet — the app-wide
    // QWidget{font-size:13px} rule overrides setFont() on any widget
    // that carries a stylesheet, which silently shrank these labels.
    m_title = new QLabel(music);
    m_title->setWordWrap(true);
    m_title->setAlignment(Qt::AlignHCenter);
    m_title->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:48px; font-weight:800;"));
    column->addWidget(m_title);
    column->addSpacing(10);

    m_artist = new QLabel(music);
    m_artist->setAlignment(Qt::AlignHCenter);
    m_artist->setStyleSheet(
        QStringLiteral("color:rgba(255,255,255,205); font-size:21px; font-weight:600;"));
    column->addWidget(m_artist);
    column->addSpacing(22);


    // Android's player stacks slider + times above the transport row;
    // the transport itself keeps its desktop-adapted sizes (below).
    auto *progressRow = new QHBoxLayout;
    progressRow->setSpacing(10);
    progressRow->addStretch(1);
    m_elapsed = new QLabel(QStringLiteral("0:00"), music);
    m_elapsed->setFixedWidth(40);
    m_elapsed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_elapsed->setStyleSheet(QStringLiteral("color:rgba(255,255,255,200); font-size:11px;"));
    m_progress = new QSlider(Qt::Horizontal, music);
    m_progress->setMaximumWidth(560);
    m_progress->setSingleStep(1000);
    m_progress->setPageStep(5000);
    m_progress->installEventFilter(this);
    m_progress->setCursor(Qt::PointingHandCursor);
    m_progress->setStyleSheet(QString::fromLatin1(kTransportSliderStyle));
    m_total = new QLabel(QStringLiteral("0:00"), music);
    m_total->setFixedWidth(40);
    m_total->setStyleSheet(QStringLiteral("color:rgba(255,255,255,200); font-size:11px;"));
    progressRow->addWidget(m_elapsed);
    progressRow->addWidget(m_progress, 1);
    progressRow->addWidget(m_total);
    progressRow->addStretch(1);
    column->addLayout(progressRow);
    column->addSpacing(12);

    // Transport (Android V4 arrangement, desktop-adapted sizes): a
    // surface-colored play pill whose corners morph with the state,
    // flanked by translucent skip tiles and smaller toggle tiles.
    auto *controls = new QHBoxLayout;
    controls->setSpacing(12);
    controls->addStretch(1);
    m_shuffle = makeControlButton(QStringLiteral("shuffle"), QStringLiteral("Shuffle"), 20, 44, 16, 20);
    auto *previous = makeControlButton(QStringLiteral("prev"), QStringLiteral("Previous"), 26, 52, 18, 38);
    m_playPause = makeControlButton(QStringLiteral("play"), QStringLiteral("Play"), 36, 72, 40, 255);
    m_playPause->setIcon(Theme::icon(QStringLiteral("play"), Qt::black, 36));
    auto *next = makeControlButton(QStringLiteral("next"), QStringLiteral("Next"), 26, 52, 18, 38);
    m_repeat = makeControlButton(QStringLiteral("repeat"), QStringLiteral("Repeat"), 20, 44, 16, 20);
    controls->addWidget(m_shuffle);
    controls->addWidget(previous);
    controls->addWidget(m_playPause);
    controls->addWidget(next);
    controls->addWidget(m_repeat);
    controls->addStretch(1);
    column->addLayout(controls);
    column->addSpacing(16);

    auto *volumeRow = new QHBoxLayout;
    volumeRow->setSpacing(8);
    volumeRow->addStretch(1);
    m_mute = makeControlButton(QStringLiteral("volume"), QStringLiteral("Mute"), 16);
    m_volume = new QSlider(Qt::Horizontal, music);
    m_volume->setRange(0, 100);
    m_volume->setSingleStep(1);
    m_volume->setPageStep(5);
    m_volume->installEventFilter(this);
    m_volume->setMaximumWidth(260);
    m_volume->setCursor(Qt::PointingHandCursor);
    m_volume->setStyleSheet(QString::fromLatin1(kTransportSliderStyle));
    volumeRow->addWidget(m_mute);
    volumeRow->addWidget(m_volume, 1);
    volumeRow->addStretch(1);
    column->addLayout(volumeRow);

    column->addStretch(1);
    content->addWidget(music, 1);

    m_lyrics = new LyricsPage(m_context, this, true);
    content->addWidget(m_lyrics, 1);

    root->addLayout(content, 1);

    // Keep keyboard focus on the player itself: a clicked slider or the
    // lyrics list would otherwise swallow the arrow keys meant for seeking
    // and volume (see keyPressEvent).
    for (QWidget *widget : {static_cast<QWidget *>(m_progress), static_cast<QWidget *>(m_volume),
                            static_cast<QWidget *>(m_lyrics)})
        widget->setFocusPolicy(Qt::NoFocus);
    for (QAbstractScrollArea *area : m_lyrics->findChildren<QAbstractScrollArea *>())
        area->setFocusPolicy(Qt::NoFocus);

    // Idle chrome: every transport/top-bar widget fades together after
    // a few seconds without mouse movement (ivLyrics fullscreen does
    // the same); the artwork, title and lyrics stay on screen.
    m_chromeWidgets = {close, minimize, expand, brand, m_shuffle, previous,
                       m_playPause, next, m_repeat, m_elapsed, m_progress, m_total,
                       m_mute, m_volume};
    for (QWidget *widget : m_chromeWidgets) {
        auto *effect = new QGraphicsOpacityEffect(widget);
        widget->setGraphicsEffect(effect);
        m_chromeEffects.append(effect);
    }
    m_chromeTimer = new QTimer(this);
    m_chromeTimer->setSingleShot(true);
    m_chromeTimer->setInterval(2600);
    connect(m_chromeTimer, &QTimer::timeout, this, [this] {
        if (!m_seeking)
            setChromeOpacity(0.0);
        else
            m_chromeTimer->start();
    });
    m_blobTimer = new QTimer(this);
    m_blobTimer->setInterval(50);
    connect(m_blobTimer, &QTimer::timeout, this, [this] { update(); });
    m_bgFadeAnim = new QVariantAnimation(this);
    m_bgFadeAnim->setStartValue(0.0);
    m_bgFadeAnim->setEndValue(1.0);
    // Android's player background crossfades over 1000 ms.
    m_bgFadeAnim->setDuration(1000);
    m_bgFadeAnim->setEasingCurve(Theme::easeOutQuint());
    connect(m_bgFadeAnim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_bgFade = value.toReal();
                update();
            });

    PlayerController *player = &m_context.playerController;
    followNowPlaying(m_context, this,
                     {[this](const Track &track) { updateTrack(track); },
                      [this](bool playing) { updatePlayback(playing); },
                      [this](int positionMs, int durationMs) { updatePositionMs(positionMs, durationMs); }});
    connect(player, &PlayerController::positionChanged, this, [this](int position, int duration) {
        if (!discordPlaying(m_context))
            updatePosition(position, duration);
    });
    m_smoothTimer = new QTimer(this);
    m_smoothTimer->setInterval(33);
    connect(m_smoothTimer, &QTimer::timeout, this, &FullscreenPlayer::smoothTick);
    m_bgDebounce = new QTimer(this);
    m_bgDebounce->setSingleShot(true);
    m_bgDebounce->setInterval(120);
    connect(m_bgDebounce, &QTimer::timeout, this, [this] { refreshBackground(); });
    // Not started here: updateSmoothTimer() runs it only while this
    // (usually hidden, lazy-singleton) view is shown and playing.
    connect(player, &PlayerController::volumeChanged, this,
            &FullscreenPlayer::updateVolume);
    connect(player, &PlayerController::shuffleChanged, this,
            &FullscreenPlayer::updateShuffle);
    connect(player, &PlayerController::repeatChanged, this,
            &FullscreenPlayer::updateRepeat);

    connect(m_playPause, &QToolButton::clicked, this, [this] { nowPlayingTogglePlay(m_context); });
    connect(previous, &QToolButton::clicked, this, [this] { nowPlayingPrevious(m_context); });
    connect(next, &QToolButton::clicked, this, [this] { nowPlayingNext(m_context); });
    connect(m_shuffle, &QToolButton::clicked, player, &PlayerController::toggleShuffle);
    connect(m_repeat, &QToolButton::clicked, player, &PlayerController::cycleRepeat);
    connect(m_mute, &QToolButton::clicked, player, &PlayerController::toggleMute);
    connect(m_volume, &QSlider::valueChanged, player, &PlayerController::setVolume);

    connect(m_progress, &QSlider::sliderPressed, this, [this] { m_seeking = true; });
    connect(m_progress, &QSlider::sliderReleased, this, [this] {
        m_seeking = false;
        seekOrSnapBack();
    });
    connect(m_progress, &QSlider::valueChanged, this, [this](int value) {
        if (!m_seeking)
            return;
        m_elapsed->setText(formatDuration(value / 1000));
    });

    connect(close, &QToolButton::clicked, this, &FullscreenPlayer::closeRequested);
    connect(minimize, &QToolButton::clicked, this, &FullscreenPlayer::minimizeRequested);
    connect(expand, &QToolButton::clicked, this, &FullscreenPlayer::expandRequested);



    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (!m_track.coverKey.isEmpty() && ArtworkCache::keyFor(m_track) == key) {
                    m_cover->setCover(m_track.coverKey, m_track.color1, m_track.color2);
                    refreshBackground();
                }
            });

    if (player->hasTrack())
        updateTrack(player->currentTrack());
    updatePlayback(player->isPlaying());
    updateVolume(player->volume(), player->muted());
    updateShuffle(player->shuffleEnabled());
    updateRepeat(int(player->repeatMode()));
}

QToolButton *FullscreenPlayer::makeTopButton(const QString &icon, const QString &tooltip)
{
    auto *button = new QToolButton(this);
    button->setIcon(Theme::icon(icon, Qt::white, 14));
    button->setIconSize(QSize(14, 14));
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedSize(32, 32);
    button->setAutoRaise(true);
    button->setStyleSheet(QStringLiteral(
        "QToolButton { border:none; border-radius:16px; background:transparent; }"
        "QToolButton:hover { background:rgba(255,255,255,30); }"));
    return button;
}

QToolButton *FullscreenPlayer::makeControlButton(const QString &icon,
                                                const QString &tooltip, int size, int extent, int radius, int bgAlpha)
{
    auto *button = new QToolButton(this);
    button->setIcon(Theme::icon(icon, Qt::white, size));
    button->setIconSize(QSize(size, size));
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoRaise(true);
    const int buttonExtent = extent >= 0 ? extent : size + 22;
    const int buttonRadius = radius >= 0 ? radius : buttonExtent / 2;
    button->setFixedSize(buttonExtent, buttonExtent);
    button->setStyleSheet(QStringLiteral(
        "QToolButton { border:none; border-radius:%1px; background:rgba(255,255,255,%2); }"
        "QToolButton:hover { background:rgba(255,255,255,%3); }"
        "QToolButton:pressed { background:rgba(255,255,255,%4); }")
        .arg(buttonRadius)
        .arg(bgAlpha)
        .arg(qMin(255, bgAlpha + 30))
        .arg(qMin(255, bgAlpha + 55)));
    return button;
}

void FullscreenPlayer::applyPlayRadius(int radius)
{
    m_playRadius = radius;
    if (m_playPause) {
        m_playPause->setStyleSheet(QStringLiteral(
            "QToolButton { border:none; border-radius:%1px; background:#FFFFFF; }"
            "QToolButton:hover { background:#FFFFFF; }"
            "QToolButton:pressed { background:rgba(255,255,255,200); }")
            .arg(radius));
    }
}

void FullscreenPlayer::updateTrack(const Track &track)
{
    m_track = track;
    ensureDisplayData(m_track);
    m_cover->setCover(m_track.coverKey, m_track.color1, m_track.color2);
    // The blur-64 cover shadow re-renders offscreen on every frame of
    // the 320 ms cover fade; disable it until the fade settles.
    if (m_coverShadow) {
        m_coverShadow->setEnabled(false);
        QTimer::singleShot(340, this, [this] {
            if (m_coverShadow)
                m_coverShadow->setEnabled(true);
        });
    }
    m_title->setText(m_track.title);
    m_artist->setText(m_track.artist);


    const int length = m_track.title.length();
    const int titleSize = length > 55 ? 30 : length > 40 ? 36 : length > 26 ? 42 : 48;
    m_title->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:%1px; font-weight:800;")
                               .arg(titleSize));

    m_targetPositionMs = 0;
    m_durationMs = qint64(m_track.durationSec) * 1000;
    m_positionClock.restart();
    {
        const QSignalBlocker blocker(m_progress);
        m_progress->setRange(0, int(qMax<qint64>(1, m_durationMs)));
        m_progress->setValue(0);
    }
    m_elapsed->setText(QStringLiteral("0:00"));
    m_total->setText(formatDuration(m_track.durationSec));
    refreshBackground();
}

void FullscreenPlayer::updatePlayback(bool playing)
{
    m_playing = playing;
    m_playPause->setIcon(
        Theme::icon(playing ? QStringLiteral("pause") : QStringLiteral("play"), Qt::black, 36));
    m_playPause->setToolTip(playing ? QStringLiteral("Pause") : QStringLiteral("Play"));
    // Corner morph (Android: 90 ms linear tween, tighter while playing).
    const int targetRadius = playing ? 26 : 40;
    if (!m_playRadiusAnim) {
        m_playRadiusAnim = new QVariantAnimation(this);
        m_playRadiusAnim->setDuration(90);
        m_playRadiusAnim->setEasingCurve(QEasingCurve::Linear);
        connect(m_playRadiusAnim, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value) { applyPlayRadius(value.toInt()); });
    }
    m_playRadiusAnim->stop();
    m_playRadiusAnim->setStartValue(m_playRadius);
    m_playRadiusAnim->setEndValue(targetRadius);
    m_playRadiusAnim->start();
    if (!playing)
        smoothTick(); // final sync to the last reported position
    updateSmoothTimer();
    updateBlobTimer();
}

void FullscreenPlayer::updateSmoothTimer()
{
    const bool want = m_playing && isVisible();
    if (want && !m_smoothTimer->isActive())
        m_smoothTimer->start();
    else if (!want && m_smoothTimer->isActive())
        m_smoothTimer->stop();
}

FullscreenPlayer::~FullscreenPlayer()
{
    setDisplayAwake(false);
}

void FullscreenPlayer::setDisplayAwake(bool awake)
{
    if (m_displayAwake == awake)
        return;
    m_displayAwake = awake;
    setThreadDisplayAwake(awake);
}

void FullscreenPlayer::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    setDisplayAwake(true);
    smoothTick(); // sync slider/labels to the current position
    updateSmoothTimer();
    updateBlobTimer();
    pokeChrome();
    refreshBackground();
}

void FullscreenPlayer::hideEvent(QHideEvent *event)
{
    setDisplayAwake(false);
    m_smoothTimer->stop();
    if (m_blobTimer)
        m_blobTimer->stop();
    if (m_chromeTimer)
        m_chromeTimer->stop();
    setChromeOpacity(1.0);
    QWidget::hideEvent(event);
}

void FullscreenPlayer::mouseMoveEvent(QMouseEvent *event)
{
    pokeChrome();
    QWidget::mouseMoveEvent(event);
}

void FullscreenPlayer::pokeChrome()
{
    if (!isVisible())
        return;
    if (!m_chromeVisible)
        setChromeOpacity(1.0);
    if (m_chromeTimer)
        m_chromeTimer->start();
}

void FullscreenPlayer::setChromeOpacity(qreal opacity)
{
    m_chromeVisible = opacity > 0.05;
    for (QWidget *widget : m_chromeWidgets)
        widget->setAttribute(Qt::WA_TransparentForMouseEvents, !m_chromeVisible);
    if (m_chromeVisible)
        unsetCursor();
    else
        setCursor(Qt::BlankCursor);

    if (m_chromeAnim) {
        m_chromeAnim->stop();
        delete m_chromeAnim;
        m_chromeAnim = nullptr;
    }
    const qreal from = m_chromeEffects.isEmpty() ? opacity : m_chromeEffects.first()->opacity();
    if (qAbs(from - opacity) < 0.01) {
        for (QGraphicsOpacityEffect *effect : m_chromeEffects)
            effect->setOpacity(opacity);
        return;
    }
    auto *anim = new QVariantAnimation(this);
    anim->setStartValue(from);
    anim->setEndValue(opacity);
    anim->setDuration(320);
    anim->setEasingCurve(Theme::easeOutQuint());
    connect(anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const qreal v = value.toReal();
        for (QGraphicsOpacityEffect *effect : m_chromeEffects)
            effect->setOpacity(v);
    });
    connect(anim, &QVariantAnimation::finished, this, [this, anim] {
        if (m_chromeAnim == anim)
            m_chromeAnim = nullptr;
        anim->deleteLater();
    });
    m_chromeAnim = anim;
    anim->start();
}

void FullscreenPlayer::updateBlobTimer()
{
    if (!m_blobTimer)
        return;
    // As on LyricsPage: no 20 fps repaints while paused (blob phase is
    // clock-based, so playback resumes it seamlessly).
    const bool want = isVisible() && m_playing;
    if (want && !m_blobTimer->isActive()) {
        if (!m_blobClock.isValid())
            m_blobClock.start();
        m_blobTimer->start();
    } else if (!want && m_blobTimer->isActive()) {
        m_blobTimer->stop();
    }
}

void FullscreenPlayer::updatePosition(int position, int duration)
{
    m_targetPositionMs = qint64(position) * 1000;
    if (duration > 0)
        m_durationMs = qint64(duration) * 1000;
    m_positionClock.restart();
}

void FullscreenPlayer::updatePositionMs(int positionMs, int durationMs)
{
    m_targetPositionMs = positionMs;
    if (durationMs > 0)
        m_durationMs = durationMs;
    m_positionClock.restart();
    // While paused the smooth timer is stopped; sync directly (arrow-key
    // seek) instead of waiting for the next tick.
    if (!m_playing)
        smoothTick();
}

void FullscreenPlayer::smoothTick()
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
        if (m_progress->value() != int(predicted))
            m_progress->setValue(int(predicted));
    }
    // Change-guard the labels like PlayerBar does: setText() forces
    // layout/paint checks even for an identical string, 30x/s.
    const QString elapsedText = formatDuration(int(predicted / 1000));
    if (m_elapsed->text() != elapsedText)
        m_elapsed->setText(elapsedText);
    const QString totalText = formatDuration(int(m_durationMs / 1000));
    if (m_total->text() != totalText)
        m_total->setText(totalText);
}

void FullscreenPlayer::updateVolume(int volume, bool muted)
{
    const QSignalBlocker blocker(m_volume);
    m_volume->setValue(volume);
    m_mute->setIcon(Theme::icon(muted || volume == 0 ? QStringLiteral("mute")
                                                    : QStringLiteral("volume"),
                               Qt::white, 16));
    m_mute->setToolTip(muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
}

void FullscreenPlayer::updateShuffle(bool enabled)
{
    m_shuffle->setIcon(Theme::icon(QStringLiteral("shuffle"),
                                   enabled ? QColor(Qt::white)
                                           : QColor(255, 255, 255, 153),
                                   20));
    // Android toggle tiles: faint ground when off, stronger when on.
    m_shuffle->setStyleSheet(QStringLiteral(
        "QToolButton { border:none; border-radius:16px; background:rgba(255,255,255,%1); }"
        "QToolButton:hover { background:rgba(255,255,255,%2); }"
        "QToolButton:pressed { background:rgba(255,255,255,%3); }")
        .arg(enabled ? 51 : 20)
        .arg(enabled ? 81 : 50)
        .arg(enabled ? 106 : 75));
    m_shuffle->setToolTip(enabled ? QStringLiteral("Disable shuffle")
                                  : QStringLiteral("Enable shuffle"));
}

void FullscreenPlayer::updateRepeat(int mode)
{
    m_repeat->setIcon(Theme::icon(mode == 2 ? QStringLiteral("repeat-one")
                                            : QStringLiteral("repeat"),
                                  mode > 0 ? QColor(Qt::white)
                                           : QColor(255, 255, 255, 153),
                                  20));
    m_repeat->setStyleSheet(QStringLiteral(
        "QToolButton { border:none; border-radius:16px; background:rgba(255,255,255,%1); }"
        "QToolButton:hover { background:rgba(255,255,255,%2); }"
        "QToolButton:pressed { background:rgba(255,255,255,%3); }")
        .arg(mode > 0 ? 51 : 20)
        .arg(mode > 0 ? 81 : 50)
        .arg(mode > 0 ? 106 : 75));
    m_repeat->setToolTip(mode == 2 ? QStringLiteral("Repeat one")
                                   : mode == 1 ? QStringLiteral("Repeat all")
                                               : QStringLiteral("Enable repeat"));
}

void FullscreenPlayer::refreshBackground()
{
    QSize backdropSize = size();
    if (backdropSize.isEmpty())
        backdropSize = QSize(640, 480);
    if (qMax(backdropSize.width(), backdropSize.height()) > 480)
        backdropSize.scale(480, 480, Qt::KeepAspectRatio);
    const quint64 generation = ++m_bgGeneration;
    const QImage art = Theme::coverFor(m_track, 320).toImage();

    // Blurred artwork with baked shade, generated off the UI thread
    // (Theme::artworkBackdrop). The drifting colour blobs are painted
    // live in paintEvent; on a track change the new backdrop crossfades
    // over the old one with a faint scale settle (ivLyrics hand-off).
    QThreadPool::globalInstance()->start([art, backdropSize, generation, this] {
        const QImage full = Theme::artworkBackdrop(art, backdropSize);
        QMetaObject::invokeMethod(
            this,
            [this, generation, full] {
                if (generation != m_bgGeneration)
                    return;
                if (full.isNull()) {
                    m_backgroundFull = QPixmap();
                    m_backgroundPrevious = QPixmap();
                    m_bgFade = 1.0;
                } else {
                    m_backgroundPrevious = m_backgroundFull;
                    m_backgroundFull = QPixmap::fromImage(full);
                    m_bgFade = m_backgroundPrevious.isNull() ? 1.0 : 0.0;
                    if (!m_backgroundPrevious.isNull() && m_bgFadeAnim)
                        m_bgFadeAnim->start();
                }
                update();
            },
            Qt::QueuedConnection);
    });
}

void FullscreenPlayer::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    auto drawBackdrop = [&painter, this](const QPixmap &pixmap, qreal scale, qreal opacity) {
        if (pixmap.isNull() || opacity <= 0.0)
            return;
        const qreal growX = rect().width() * (scale - 1.0) / 2.0;
        const qreal growY = rect().height() * (scale - 1.0) / 2.0;
        const QRectF target = QRectF(rect()).adjusted(-growX, -growY, growX, growY);
        painter.setOpacity(opacity);
        painter.drawPixmap(target, pixmap, QRectF(QPointF(0, 0), pixmap.size()));
        painter.setOpacity(1.0);
    };

    if (!m_backgroundFull.isNull()) {
        // Gradient + vignette overlays are baked into the backdrop.
        if (!m_backgroundPrevious.isNull() && m_bgFade < 1.0) {
            drawBackdrop(m_backgroundPrevious, 1.0, 1.0);
            drawBackdrop(m_backgroundFull, 1.06 + 0.04 * m_bgFade, m_bgFade);
        } else {
            drawBackdrop(m_backgroundFull, 1.10, 1.0);
        }
    } else {
        const QColor base = m_track.color1.isValid() ? m_track.color1.darker(230)
                                                     : QColor("#221E27");
        painter.fillRect(rect(), base);
        QLinearGradient gradient(0, 0, 0, height());
        gradient.setColorAt(0.0, QColor(0, 0, 0, 105));
        gradient.setColorAt(0.55, QColor(0, 0, 0, 80));
        gradient.setColorAt(1.0, QColor(0, 0, 0, 165));
        painter.fillRect(rect(), gradient);

        QRadialGradient vignette(rect().center(), qMax(width(), height()) * 0.75);
        vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
        vignette.setColorAt(1.0, QColor(0, 0, 0, 140));
        painter.fillRect(rect(), vignette);
    }

    if (!m_blobClock.isValid())
        m_blobClock.start();
    Theme::paintBackdropBlobs(painter, rect(), m_track.color1, m_track.color2,
                              m_blobClock.elapsed() / 1000.0);
}

void FullscreenPlayer::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);

    if (m_cover) {
        const int side = qBound(150, qMin(width() / 5, height() - 500), 400);
        m_cover->setFixedSize(side, side);
    }
    if (m_bgDebounce)
        m_bgDebounce->start();




}

bool FullscreenPlayer::eventFilter(QObject *watched, QEvent *event)
{



    if (event->type() == QEvent::MouseMove)
        pokeChrome();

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
                // Grab the mouse for the drag (see PlayerBar): without
                // it, moves stop arriving once the cursor leaves the
                // thin slider rect and the value freezes mid-drag.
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
                seekOrSnapBack();
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FullscreenPlayer::keyPressEvent(QKeyEvent *event)
{
    pokeChrome();
    PlayerController *player = &m_context.playerController;
    switch (event->key()) {
    case Qt::Key_Escape:
        emit closeRequested();
        return;
    case Qt::Key_Space:
        player->togglePlay();
        return;
    case Qt::Key_M:
        player->toggleMute();
        return;
    case Qt::Key_Up:
        player->setVolume(qMin(100, player->volume() + 5));
        return;
    case Qt::Key_Down:
        player->setVolume(qMax(0, player->volume() - 5));
        return;
    case Qt::Key_Left:
        if (!discordPlaying(m_context))
            player->seekTo(qMax(0, player->positionSeconds() - 5));
        return;
    case Qt::Key_Right:
        if (!discordPlaying(m_context))
            player->seekTo(player->positionSeconds() + 5);
        return;
    default:
        break;
    }
    QWidget::keyPressEvent(event);
}

// The Discord bot cannot seek: the slider goes back to where it plays.
void FullscreenPlayer::seekOrSnapBack()
{
    if (discordPlaying(m_context)) {
        m_targetPositionMs = m_context.backend.discordRemote()->positionMilliseconds();
    } else {
        m_context.playerController.seekTo(m_progress->value() / 1000);
        m_targetPositionMs = m_progress->value();
    }
    m_positionClock.restart();
}
