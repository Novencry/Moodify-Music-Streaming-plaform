// From Uiverse.io by Vosoone - https://uiverse.io/Vosoone/orange-dog-20
// MIT License, Copyright (c) Vosoone (Vosoone)
#include "TrayMusicCard.h"

#include "CoverWidget.h"
#include "PlayerController.h"
#include "Theme.h"

#include <QApplication>
#include <QDateTime>
#include <QEvent>
#include <QFontMetrics>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <cmath>
#include <functional>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif

using namespace moodify;

namespace {

// The source card is max-width 420px with 18px padding; the widget adds a
// margin around it for the drop shadow (box-shadow 0 8px 20px rgba(0,0,0,.4)).
// Sized down from the source (320px wide) to sit comfortably as a tray popup.
constexpr int kCardWidth = 320;
constexpr int kCardHeight = 178;
constexpr int kShadowMargin = 12;
constexpr int kCardRadius = 28;

#ifdef Q_OS_WIN
// Ask Windows to blur whatever is behind the card (acrylic accent policy
// plus DWM blur-behind; either alone still leaves a frosted tint because
// the card paints a semi-transparent black fill over the result).
struct AccentPolicy
{
    int accentState;
    int accentFlags;
    unsigned int gradientColor;
    int animationId;
};
struct WindowCompositionAttributeData
{
    int attribute;
    void *data;
    std::size_t size;
};
using SetWindowCompositionAttributeFn = BOOL(WINAPI *)(HWND, WindowCompositionAttributeData *);

void applyNativeBlur(HWND hwnd)
{
    if (!hwnd)
        return;

    if (HMODULE user32 = LoadLibraryW(L"user32.dll")) {
        if (auto *fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
                GetProcAddress(user32, "SetWindowCompositionAttribute"))) {
            // ACCENT_ENABLE_ACRYLIC_BLUR_BEHIND (4), WCA_ACCENT_POLICY (19),
            // gradient tint 0x80 alpha black (ARGB).
            AccentPolicy policy{4, 2, 0x80000000, 0};
            WindowCompositionAttributeData data{19, &policy, sizeof(policy)};
            fn(hwnd, &data);
        }
        FreeLibrary(user32);
    }

    DWM_BLURBEHIND blur{};
    blur.fEnable = TRUE;
    blur.hRgnBlur = nullptr;
    DwmEnableBlurBehindWindow(hwnd, &blur);
}
#endif

} // namespace

// The bouncing equalizer bars from the source card, restyled monochrome:
// 8 solid white bars with a black outline, 3px wide with 2px gaps in a
// 38x24 box, heights pulsing 5px -> 20px over 0.8s (cosine ease-in-out
// between the keyframes), each bar delayed by i * 0.1s. Like
// BarsLoaderWidget, the animation only runs while visible; here it also
// only runs while playing (the CSS pauses it when its toggle is checked).
// (Hollow 1px outlines were tried first: at tray size they alias into a
// faint scribble, so the filled black-and-white bars read properly.)
class TrayVolumeBarsWidget : public QWidget
{
public:
    explicit TrayVolumeBarsWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(38, 24);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        m_animation = new QVariantAnimation(this);
        m_animation->setStartValue(0.0);
        m_animation->setEndValue(1.0);
        m_animation->setDuration(800);
        m_animation->setLoopCount(-1);
        m_animation->setEasingCurve(QEasingCurve::Linear);
        connect(m_animation, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value) {
                    m_phase = value.toReal();
                    update();
                });
    }

    void setAnimating(bool animating)
    {
        m_animating = animating;
        if (m_animating && isVisible())
            m_animation->start();
        else
            m_animation->stop();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        if (m_animating)
            m_animation->start();
    }

    void hideEvent(QHideEvent *event) override
    {
        m_animation->stop();
        QWidget::hideEvent(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::black, 1.0));
        painter.setBrush(Qt::white);

        constexpr qreal kTwoPi = 6.283185307179586;
        for (int i = 0; i < 8; ++i) {
            // CSS: animation-delay of i * 0.1s on a 0.8s loop.
            qreal cycle = std::fmod(m_phase + i * 0.125, 1.0);
            const int barHeight = int(qRound(12.5 - 7.5 * std::cos(kTwoPi * cycle)));
            const int x = i * 5;
            const int y = height() - barHeight;
            painter.drawRoundedRect(QRect(x, y, 3, barHeight), 1.5, 1.5);
        }
    }

private:
    QVariantAnimation *m_animation = nullptr;
    qreal m_phase = 0.0;
    bool m_animating = false;
};

// The source progress bar, restyled monochrome: 6px hollow track
// (white outline), solid white fill, white handle with a soft shadow
// (no outline stroke: a black ring around the handle cuts across the
// fill and makes the handle look detached from it at small fractions).
// Clicking or dragging seeks; the fraction preview follows the pointer
// while dragging and the seek lands on release.
class TrayProgressWidget : public QWidget
{
public:
    explicit TrayProgressWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedHeight(12);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);
    }

    void setFraction(qreal fraction)
    {
        fraction = qBound(qreal(0.0), fraction, qreal(1.0));
        if (qFuzzyCompare(m_fraction, fraction))
            return;
        m_fraction = fraction;
        update();
    }

    bool isSeeking() const { return m_seeking; }

    // (fraction, finished): finished is true only on mouse release.
    std::function<void(qreal, bool)> seekCallback;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        constexpr int kHandleRadius = 5;
        const QRectF track(kHandleRadius, (height() - 6) / 2.0,
                           qMax(0, width() - 2 * kHandleRadius), 6);
        painter.setPen(QPen(QColor(255, 255, 255, 160), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(track, 3, 3);

        const qreal fillWidth = m_fraction * track.width();
        if (fillWidth > 0) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(Qt::white);
            painter.drawRoundedRect(QRectF(track.left(), track.top(), fillWidth, 6), 3, 3);
        }

        const QPointF handle(track.left() + fillWidth, height() / 2.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 110));
        painter.drawEllipse(QRectF(handle.x() - kHandleRadius, handle.y() - kHandleRadius + 1,
                                   2 * kHandleRadius, 2 * kHandleRadius));
        painter.setBrush(Qt::white);
        painter.drawEllipse(QRectF(handle.x() - kHandleRadius, handle.y() - kHandleRadius,
                                   2 * kHandleRadius, 2 * kHandleRadius));
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_seeking = true;
            applySeek(event, false);
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_seeking && (event->buttons() & Qt::LeftButton)) {
            applySeek(event, false);
            event->accept();
            return;
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_seeking && event->button() == Qt::LeftButton) {
            m_seeking = false;
            applySeek(event, true);
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    qreal fractionForX(qreal x) const
    {
        constexpr int kHandleRadius = 5;
        const qreal trackWidth = width() - 2 * kHandleRadius;
        if (trackWidth <= 0)
            return 0.0;
        return qBound(qreal(0.0), (x - kHandleRadius) / trackWidth, qreal(1.0));
    }

    void applySeek(QMouseEvent *event, bool finished)
    {
        const qreal fraction = fractionForX(event->position().x());
        setFraction(fraction);
        if (seekCallback)
            seekCallback(fraction, finished);
    }

    qreal m_fraction = 0.0;
    bool m_seeking = false;
};

TrayMusicCard::TrayMusicCard(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_TranslucentBackground);

    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(20);
    shadow->setOffset(0, 8);
    shadow->setColor(QColor(0, 0, 0, 102));
    setGraphicsEffect(shadow);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(kShadowMargin + 14, kShadowMargin + 14,
                             kShadowMargin + 14, kShadowMargin + 14);
    root->setSpacing(10);

    // Track row: artwork, title/artist, bouncing bars.
    auto *trackRow = new QHBoxLayout;
    trackRow->setContentsMargins(0, 0, 0, 0);
    trackRow->setSpacing(10);

    m_cover = new CoverWidget(this);
    m_cover->setFixedSize(48, 48);
    m_cover->setCornerRadius(12);
    m_cover->setHoverPlayEnabled(false);
    m_cover->setToolTip(tr("Open Moodify"));
    connect(m_cover, &CoverWidget::clicked, this, [this] { emit openAppRequested(); });
    trackRow->addWidget(m_cover);

    auto *details = new QVBoxLayout;
    details->setContentsMargins(0, 0, 0, 0);
    details->setSpacing(2);

    m_title = new QLabel(this);
    m_title->setStyleSheet(QStringLiteral(
        "color: rgb(255, 255, 255); font-size: 16px; font-weight: 600;"));
    details->addStretch(1);
    details->addWidget(m_title);

    m_artist = new QLabel(this);
    m_artist->setStyleSheet(QStringLiteral(
        "color: rgb(209, 209, 214); font-size: 12px;"));
    details->addWidget(m_artist);
    details->addStretch(1);
    trackRow->addLayout(details, 1);

    m_bars = new TrayVolumeBarsWidget(this);
    trackRow->addWidget(m_bars, 0, Qt::AlignVCenter);
    root->addLayout(trackRow);

    // Playback section: times, progress, controls.
    auto *playback = new QVBoxLayout;
    playback->setContentsMargins(0, 0, 0, 0);
    playback->setSpacing(6);

    auto *timeRow = new QHBoxLayout;
    timeRow->setContentsMargins(0, 0, 0, 0);
    const QString timeStyle = QStringLiteral(
        "color: rgb(142, 142, 147); font-size: 11px;");
    m_elapsed = new QLabel(this);
    m_elapsed->setStyleSheet(timeStyle);
    m_remaining = new QLabel(this);
    m_remaining->setStyleSheet(timeStyle);
    timeRow->addWidget(m_elapsed);
    timeRow->addStretch(1);
    timeRow->addWidget(m_remaining);
    playback->addLayout(timeRow);

    m_progress = new TrayProgressWidget(this);
    playback->addWidget(m_progress);

    PlayerController *player = PlayerController::instance();
    m_progress->seekCallback = [this, player](qreal fraction, bool finished) {
        if (finished && m_durationMs > 0)
            player->seekTo(int(qRound(fraction * m_durationMs / 1000.0)));
    };

    auto makeButton = [this](const QString &iconName, int iconSize,
                             const QString &toolTip, bool hoverCircle) {
        auto *button = new QPushButton(
            Theme::icon(iconName, Qt::white, iconSize), QString(), this);
        button->setFixedSize(44, 44);
        button->setIconSize(QSize(iconSize, iconSize));
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolTip(toolTip);
        QString style = QStringLiteral(
            "QPushButton { background: transparent; border: none; "
            "border-radius: 22px; outline: none; }");
        if (hoverCircle) {
            // Only the play/pause and radar buttons get a hover disc in
            // the source card; previous/next stay transparent.
            style += QStringLiteral(
                "QPushButton:hover { background: rgba(255, 255, 255, 26); }"
                "QPushButton:pressed { background: rgba(255, 255, 255, 46); }");
        }
        button->setStyleSheet(style);
        return button;
    };

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(14);
    buttonRow->addSpacing(16);

    QPushButton *previous = makeButton(QStringLiteral("prev"), 18,
                                       tr("Previous"), false);
    connect(previous, &QPushButton::clicked, player, &PlayerController::previous);
    buttonRow->addWidget(previous);

    m_playPause = makeButton(QStringLiteral("play"), 24, tr("Play"), true);
    connect(m_playPause, &QPushButton::clicked, player, &PlayerController::togglePlay);
    buttonRow->addWidget(m_playPause);

    QPushButton *next = makeButton(QStringLiteral("next"), 18, tr("Next"), false);
    connect(next, &QPushButton::clicked, player, &PlayerController::next);
    buttonRow->addWidget(next);

    buttonRow->addStretch(1);

    // Inert in the source card; here it opens the main window.
    QPushButton *open = makeButton(QStringLiteral("radar"), 16,
                                   tr("Open Moodify"), true);
    connect(open, &QPushButton::clicked, this, [this] { emit openAppRequested(); });
    buttonRow->addWidget(open);
    playback->addLayout(buttonRow);

    root->addLayout(playback);

    setFixedSize(kCardWidth + 2 * kShadowMargin, kCardHeight + 2 * kShadowMargin);

    connect(player, &PlayerController::trackChanged, this,
            [this](const Track &track) { setTrack(track); });
    connect(player, &PlayerController::playbackStateChanged, this,
            [this](bool playing) { setPlaying(playing); });
    connect(player, &PlayerController::positionMillisecondsChanged, this,
            [this](int positionMs, int durationMs) { setPosition(positionMs, durationMs); });

    // Dismiss on any press outside the card (the tray-click toggle in
    // MainWindow handles clicks on the tray icon itself, which do not
    // arrive as Qt mouse events).
    qApp->installEventFilter(this);

    if (player->hasTrack())
        setTrack(player->currentTrack());
    else
        setTrack(Track());
    setPlaying(player->isPlaying());
    setPosition(player->positionMilliseconds(), player->durationSeconds() * 1000);
}

void TrayMusicCard::setTrack(const Track &track)
{
    m_durationMs = track.durationSec * 1000;
    m_progress->setFraction(0.0);
    m_elapsed->setText(formatDuration(0));
    m_remaining->setText(formatDuration(track.durationSec));

    const bool hasTrack = !track.title.isEmpty() || !track.artist.isEmpty()
        || !track.id.isEmpty();
    const QString title = hasTrack
        ? (track.title.isEmpty() ? tr("Unknown title") : track.title)
        : tr("Nothing playing");
    const QString artist = hasTrack
        ? (track.artist.isEmpty() ? tr("Unknown artist") : track.artist)
        : tr("Moodify");

    constexpr int kTextWidth = 186;
    // Measure with the stylesheet pixel sizes (16px title / 12px artist):
    // QLabel::font() does not reflect stylesheet font-size, so measuring
    // with it elides long titles at the wrong width.
    QFont titleFont = m_title->font();
    titleFont.setPixelSize(16);
    const QFontMetrics titleMetrics(titleFont);
    m_title->setText(titleMetrics.elidedText(title, Qt::ElideRight, kTextWidth));
    m_title->setToolTip(title);
    QFont artistFont = m_artist->font();
    artistFont.setPixelSize(12);
    const QFontMetrics artistMetrics(artistFont);
    m_artist->setText(artistMetrics.elidedText(artist, Qt::ElideRight, kTextWidth));
    m_artist->setToolTip(artist);

    // No artwork gradient: fall back to a monochrome placeholder.
    const QColor color1 = track.color1.isValid()
        ? track.color1 : QColor(QStringLiteral("#e8e8e8"));
    const QColor color2 = track.color2.isValid()
        ? track.color2 : QColor(QStringLiteral("#8e8e8e"));
    m_cover->setCover(track.coverKey, color1, color2);
}

void TrayMusicCard::setPlaying(bool playing)
{
    m_playing = playing;
    m_playPause->setIcon(Theme::icon(
        playing ? QStringLiteral("pause") : QStringLiteral("play"), Qt::white, 24));
    m_playPause->setToolTip(playing ? tr("Pause") : tr("Play"));
    updateBarsAnimation();
}

void TrayMusicCard::setPosition(int positionMs, int durationMs)
{
    if (m_progress->isSeeking())
        return;
    if (durationMs > 0)
        m_durationMs = durationMs;

    const qreal fraction = m_durationMs > 0
        ? qBound(qreal(0.0), qreal(positionMs) / qreal(m_durationMs), qreal(1.0))
        : 0.0;
    m_progress->setFraction(fraction);
    m_elapsed->setText(formatDuration(qMax(0, positionMs / 1000)));
    m_remaining->setText(formatDuration(qMax(0, (m_durationMs - positionMs) / 1000)));
}

void TrayMusicCard::updateBarsAnimation()
{
    if (m_bars)
        m_bars->setAnimating(m_playing);
}

void TrayMusicCard::hideExplicit()
{
    m_explicitHide = true;
    hide();
    m_explicitHide = false;
    m_lastAutoHideMs = 0;
}

bool TrayMusicCard::consumeAutoHide()
{
    if (m_lastAutoHideMs == 0)
        return false;
    const qint64 elapsedMs = QDateTime::currentMSecsSinceEpoch() - m_lastAutoHideMs;
    m_lastAutoHideMs = 0;
    return elapsedMs <= 400;
}

void TrayMusicCard::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // Semi-transparent black over the native blur behind the window
    // (see applyNativeBlur), with a faint white outline defining the edge.
    painter.setPen(QPen(QColor(255, 255, 255, 80), 1.0));
    painter.setBrush(QColor(0, 0, 0, 150));
    const QRect cardRect = rect().adjusted(kShadowMargin, kShadowMargin,
                                           -kShadowMargin, -kShadowMargin);
    painter.drawRoundedRect(cardRect, kCardRadius, kCardRadius);
}

void TrayMusicCard::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
#ifdef Q_OS_WIN
    applyNativeBlur(reinterpret_cast<HWND>(winId()));
#endif
    updateBarsAnimation();
}

void TrayMusicCard::hideEvent(QHideEvent *event)
{
    if (!m_explicitHide)
        m_lastAutoHideMs = QDateTime::currentMSecsSinceEpoch();
    if (m_bars)
        m_bars->setAnimating(false);
    QWidget::hideEvent(event);
}

bool TrayMusicCard::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == qApp && isVisible()) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *mouseEvent = static_cast<QMouseEvent *>(event);
            if (!geometry().contains(mouseEvent->globalPosition().toPoint()))
                hideExplicit();
        } else if (event->type() == QEvent::KeyPress) {
            auto *keyEvent = static_cast<QKeyEvent *>(event);
            if (keyEvent->key() == Qt::Key_Escape)
                hideExplicit();
        }
    }
    return QWidget::eventFilter(watched, event);
}
