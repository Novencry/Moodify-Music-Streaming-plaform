#include "Theme.h"
#include "Theme_p.h"

#include "ArtworkCache.h"
#include "DiscordBotClient.h"
#include "Track.h"

#include <cmath>

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMenu>
#include <QProxyStyle>
#include <QRegion>
#include <QRegularExpression>
#include <QStyleFactory>
#include <QStyledItemDelegate>
#include <QWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QLocale>
#include <QTranslator>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QDebug>
#include <QFile>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHash>
#include <QSettings>
#include <QVector>
#include <QtMath>

#include <algorithm>

using namespace moodify;

namespace {

// Single owner of rounded popup windows. Popups stay opaque top-level windows
// (a per-pixel translucent window repaints unreliably on Windows); a rounded
// window mask clips the square corners instead. A widget opts in with
// Theme::roundPopup(); menus and combo popups are rounded by default.
class MoodifyStyle final : public QProxyStyle
{
public:
    using QProxyStyle::QProxyStyle;

    void polish(QWidget *widget) override
    {
        QProxyStyle::polish(widget);
        // QSS ::item rules only reach combo popups drawn by a styled delegate.
        if (auto *combo = qobject_cast<QComboBox *>(widget)) {
            if (!qobject_cast<QStyledItemDelegate *>(combo->itemDelegate()))
                combo->setItemDelegate(new QStyledItemDelegate(combo));
        }
        // Qt drops a QSS border-radius whose diameter exceeds the box, leaving
        // a square highlight, so fixed-size icon buttons under 30px take the
        // smaller radius (natural-size ones are 31px).
        if (auto *button = qobject_cast<QAbstractButton *>(widget);
            button && button->objectName() == QLatin1String("IconButton")
            && button->minimumSize() == button->maximumSize()
            && qMin(button->minimumWidth(), button->minimumHeight()) < 30)
            button->setProperty("compactIcon", true);
        if (popupRadius(widget) > 0) {
            widget->setWindowFlags(widget->windowFlags() | Qt::NoDropShadowWindowHint);
            widget->installEventFilter(this);
            applyMask(widget);
        } else if (clipRadius(widget) > 0) {
            widget->installEventFilter(this);
            applyMask(widget);
        }
    }

    void unpolish(QWidget *widget) override
    {
        widget->removeEventFilter(this);
        QProxyStyle::unpolish(widget);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            applyMask(static_cast<QWidget *>(watched));
        return QProxyStyle::eventFilter(watched, event);
    }

private:
    static int clipRadius(const QWidget *widget)
    {
        return widget->property(Theme::detail::kClipRadiusProperty).toInt();
    }

    static int popupRadius(const QWidget *widget)
    {
        const int radius = widget->property(Theme::detail::kPopupRadiusProperty).toInt();
        if (radius > 0)
            return radius;
        if (qobject_cast<const QMenu *>(widget))
            return Theme::detail::kMenuRadius;
        if (widget->inherits("QComboBoxPrivateContainer"))
            return Theme::detail::kComboPopupRadius;
        return 0;
    }

    static void applyMask(QWidget *widget)
    {
        const int regular = qMax(popupRadius(widget), clipRadius(widget));
        const int radius = regular > 0 ? Theme::corner(regular) : 0;
        const QRectF rect(widget->rect());
        QPainterPath path;
        path.addRoundedRect(rect, radius, radius);
        const QVariant roundTop = widget->property(Theme::detail::kPopupRoundTopProperty);
        if (roundTop.isValid() && !roundTop.toBool()) {
            QPainterPath top;
            top.addRect(QRectF(rect.left(), rect.top(), rect.width(), radius));
            path = path.united(top);
        }
        widget->setMask(QRegion(path.toFillPolygon().toPolygon()));
    }
};

} // namespace

namespace Theme {
// iTunes/Apple-style default accent; replaced by the dynamic artwork
// accent in setAccent() as soon as a track plays.
static constexpr QColor kDefaultAccent{0xFA, 0x2D, 0x48};
static QColor s_accent = kDefaultAccent;
static bool s_darkMode = false;
static bool s_highContrast = false;
static bool s_minimal = false;
static qreal s_fontScale = 1.0;
static ThemeMode s_themeMode = ThemeMode::Dynamic;
static bool s_themeModeLoaded = false;
static QString s_lastArtworkKey;
static bool s_haveLastArtworkKey = false;
// Dark liquid-glass palette: translucent neutral-dark surfaces tinted by
// the dynamic accent (see setAccent), light text on top.
static QColor s_surface = QColor(30, 30, 36, 53);
static QColor s_content = QColor(24, 24, 30, 48);
static QColor s_card = QColor(42, 42, 50, 58);
static QColor s_hover = QColor(64, 64, 74, 83);
static QColor s_text = QColor(0xF5, 0xF5, 0xF7);
static QColor s_muted = QColor(0xC6, 0xC6, 0xD2);

static QColor mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor(int(a.red() + (b.red() - a.red()) * t),
                  int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t),
                  int(a.alpha() + (b.alpha() - a.alpha()) * t));
}



static QColor vibrantFromImage(const QImage &image)
{
    if (image.isNull())
        return s_accent;
    struct Candidate {
        double score;
        QColor color;
    };
    QVector<Candidate> candidates;
    candidates.reserve(256);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor color = image.pixelColor(x, y);
            int h, s, v;
            color.getHsv(&h, &s, &v);
            if (v < 40)
                continue;
            candidates.append({(s / 255.0) * (v / 255.0), color});
        }
    }
    if (candidates.isEmpty())
        return s_accent;
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate &a, const Candidate &b) { return a.score > b.score; });
    const int take = qMax(1, candidates.size() / 8);
    double weight = 0;
    double r = 0;
    double g = 0;
    double b = 0;
    for (int i = 0; i < take; ++i) {
        const double w = candidates.at(i).score + 0.05;
        r += candidates.at(i).color.redF() * w;
        g += candidates.at(i).color.greenF() * w;
        b += candidates.at(i).color.blueF() * w;
        weight += w;
    }
    QColor result = QColor::fromRgbF(r / weight, g / weight, b / weight);
    int h, s, v;
    result.getHsv(&h, &s, &v);
    s = qBound(130, s, 240);
    v = qBound(85, v, 150);
    return QColor::fromHsv(h, s, v);
}

// Palette derivation from the accent, shared by setAccent() and
// applyTrackTheme() (the latter applies dark-mode + accent together
// with a single stylesheet reparse instead of two).
void recomputePalette(const QColor &accent)
{
    if (s_minimal) {
        s_surface = detail::kMinimalRaised;
        s_content = detail::kMinimalSheetColor;
        s_card = detail::kMinimalRaised;
        s_hover = detail::kMinimalHover;
        return;
    }
    if (s_highContrast) {
        // Opaque blacks: translucent glass over artwork fails contrast goals.
        s_surface = QColor(0, 0, 0, 255);
        s_content = QColor(0, 0, 0, 255);
        s_card = QColor(0, 0, 0, 255);
        s_hover = QColor(42, 42, 42, 255);
        return;
    }
    const QColor darkBase(0x1E, 0x1E, 0x24);
    auto glass = [](const QColor &color, int alpha) {
        QColor result = color;
        result.setAlpha(alpha);
        return result;
    };
    // ~19-23% opacity glass: panels are frosted glass over the blurred
    // artwork backdrop, so the artwork tints strongly through them.
    s_surface = glass(mix(darkBase, accent, 0.08), 53);
    s_content = glass(mix(darkBase, accent, 0.05), 48);
    s_card = glass(mix(darkBase, accent, 0.04), 58);
    s_hover = glass(mix(QColor(0x3E, 0x3E, 0x48), accent, 0.10), 83);
}

QColor green() { return s_accent; }
QColor accent() { return s_accent; }
QColor accentBright() { return s_accent.lighter(118); }
QColor background() { return s_minimal ? detail::kMinimalBase : s_highContrast ? QColor(0, 0, 0) : QColor(0x12, 0x12, 0x1A); }
QColor surface() { return s_surface; }
QColor card() { return s_card; }
QColor hover() { return s_hover; }
QColor muted() { return s_minimal ? detail::kMinimalMuted : s_highContrast ? QColor(0xE8, 0xE8, 0xE8) : s_muted; }
QColor text() { return s_minimal ? detail::kMinimalText : s_highContrast ? QColor(0xFF, 0xFF, 0xFF) : s_text; }

bool onSandedGlass(const QWidget *widget)
{
    // Dark mode: every panel is dark glass, so nothing counts as a
    // light slab anymore (custom painters flip via panelText/Muted).
    if (s_darkMode || !widget)
        return false;

    // Cached per widget (validated against its current parent):
    // panelText/panelMuted are called several times per row per paint,
    // and the ancestor walk copies objectName strings each time.
    const quint64 parentKey = quint64(quintptr(widget->parentWidget()));
    const QVariant cached = widget->property("_moodifySandedGlass");
    if (cached.isValid()
        && widget->property("_moodifySandedParent").toULongLong() == parentKey)
        return cached.toBool();

    bool result = false;
    for (const QWidget *p = widget; p; p = p->parentWidget()) {
        const QString name = p->objectName();
        if (name == QLatin1String("Sidebar") || name == QLatin1String("ContentCard")
            || name == QLatin1String("PlayerBar")) {
            result = true;
            break;
        }
        // Dark surfaces embedded in/near the light panels win when nearer.
        if (name == QLatin1String("RightPanel") || name == QLatin1String("ModalCard")
            || name == QLatin1String("CreateMenuPopover") || name == QLatin1String("EqCard")
            || name == QLatin1String("PlayerBarNowPlaying")) {
            result = false;
            break;
        }
    }

    auto *mutableWidget = const_cast<QWidget *>(widget);
    mutableWidget->setProperty("_moodifySandedGlass", result);
    mutableWidget->setProperty("_moodifySandedParent", parentKey);
    return result;
}

QColor panelText(const QWidget *widget)
{
    return onSandedGlass(widget) ? QColor(0x1D, 0x1D, 0x1F) : text();
}

QColor panelMuted(const QWidget *widget)
{
    return onSandedGlass(widget) ? QColor(0x55, 0x56, 0x5E) : muted();
}

// The one place the application stylesheet is (re)applied. Timing is
// logged because toggling dark/light used to visibly stutter: the
// build+apply split shows whether a hitch is string building, Qt's
// synchronous reparse/repolish of every widget, or repaint after.
static void applyStyleSheet()
{
    QElapsedTimer timer;
    timer.start();
    const QString sheet = styleSheet();
    const qint64 buildMs = timer.elapsed();
    if (QApplication *app = qobject_cast<QApplication *>(QCoreApplication::instance()))
        app->setStyleSheet(sheet);
    qInfo() << "Theme stylesheet applied: build" << buildMs << "ms,total"
            << timer.elapsed() << "ms,dark" << s_darkMode;
}

void setAccent(const QColor &accent)
{
    if (!accent.isValid() || s_minimal)
        return;
    // Every palette color derives deterministically from the accent, so
    // re-applying the same one (trackChanged + artworkReady both call
    // applyTrackTheme for the same track) would only re-parse the whole
    // stylesheet and repolish every widget for an identical result.
    if (accent == s_accent)
        return;
    s_accent = accent;
    recomputePalette(accent);
    qInfo() << "Theme accent:" << s_accent.name();
    applyStyleSheet();
}
bool darkMode() { return s_darkMode; }

void setDarkMode(bool dark)
{
    dark = dark || s_minimal;
    if (s_darkMode == dark)
        return;
    s_darkMode = dark;
    qInfo() << "Theme dark mode:" << dark;
    applyStyleSheet();
}

void applyIdleTheme()
{
    bool dark = themeMode() != ThemeMode::Light;
    if (qEnvironmentVariableIsSet("MOODIFY_FORCE_DARK"))
        dark = true;
    else if (qEnvironmentVariableIsSet("MOODIFY_FORCE_LIGHT"))
        dark = false;
    setDarkMode(dark);
}

void paintFocusRing(QPainter *painter, const QWidget *widget, const QRectF &rect, qreal radius)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(panelText(widget), 2.0));
    painter->drawRoundedRect(rect.adjusted(1, 1, -1, -1), radius, radius);
    painter->restore();
}

ThemeMode themeMode()
{
    if (!s_themeModeLoaded) {
        s_themeModeLoaded = true;
        const int saved = QSettings().value(QStringLiteral("moodify/themeMode"), 0).toInt();
        if (saved >= 0 && saved <= 3)
            s_themeMode = static_cast<ThemeMode>(saved);
        s_highContrast = s_themeMode == ThemeMode::HighContrast && !s_minimal;
        if (s_highContrast)
            recomputePalette(s_accent);
    }
    return s_themeMode;
}

void setThemeMode(ThemeMode mode)
{
    s_themeModeLoaded = true;
    s_themeMode = mode;
    QSettings().setValue(QStringLiteral("moodify/themeMode"), int(mode));
    // A mode switch must re-run the per-track analysis on the next
    // applyTrackTheme() call (Dynamic especially).
    s_haveLastArtworkKey = false;
    const bool wasHighContrast = s_highContrast;
    const bool wasDark = s_darkMode;
    s_highContrast = mode == ThemeMode::HighContrast && !s_minimal;
    if (mode == ThemeMode::Dark || mode == ThemeMode::HighContrast)
        setDarkMode(true);
    else if (mode == ThemeMode::Light)
        setDarkMode(false);
    if (s_highContrast != wasHighContrast) {
        recomputePalette(s_accent);
        // setDarkMode() already reapplied the sheet if dark flipped;
        // palette-only HC changes (Dark -> HighContrast) need one too.
        if (s_darkMode == wasDark)
            applyStyleSheet();
    }
}

namespace {
const QString kMinimalKey = QStringLiteral("moodify/settings/minimalTheme");

void applyMinimal(bool on)
{
    s_minimal = on;
    s_highContrast = themeMode() == ThemeMode::HighContrast && !on;
    s_haveLastArtworkKey = false;
    s_accent = on ? detail::kMinimalAccent : kDefaultAccent;
    s_darkMode = on || themeMode() != ThemeMode::Light;
    recomputePalette(s_accent);
}
} // namespace

bool minimal()
{
    return s_minimal;
}

void loadMinimal()
{
    const QSettings settings;
    if (settings.value(QLatin1String(moodify::DiscordBotClient::kDeveloperModeKey), false).toBool()
        && settings.value(kMinimalKey, false).toBool())
        applyMinimal(true);
}

void setMinimal(bool on)
{
    QSettings().setValue(kMinimalKey, on);
    if (on == s_minimal)
        return;
    applyMinimal(on);
    applyStyleSheet();
}

QColor minimalRowFill(bool hovered, bool selected)
{
    return QColor(255, 255, 255, selected ? 36 : hovered ? 20 : 0);
}

QColor menuSurface()
{
    return detail::kMinimalRaised;
}

int corner(int regular)
{
    if (!s_minimal)
        return regular;
    return regular > 20 ? 8 : regular > 8 ? 6 : 4;
}

QColor playGlyph()
{
    return s_minimal ? QColor(Qt::black) : QColor(Qt::white);
}

bool highContrast()
{
    return s_highContrast;
}

void loadUiLanguage(const QString &code)
{
    // Leaked on purpose: the translator must outlive every translated
    // widget, and there is exactly one for the app's lifetime.
    static auto *translator = new QTranslator(qApp);
    if (qApp)
        qApp->removeTranslator(translator);

    QString lang = code;
    if (lang.isEmpty())
        lang = QLocale::system().name().section(QLatin1Char('_'), 0, 0);
    // English (and any language without a catalog) still loads moodify_en,
    // which holds the singular/plural forms of the "%n ...(s)" strings.
    const bool loaded =
        (!lang.isEmpty() && translator->load(QStringLiteral("moodify_%1").arg(lang), QStringLiteral(":/i18n")))
        || translator->load(QStringLiteral("moodify_en"), QStringLiteral(":/i18n"));
    if (loaded && qApp)
        qApp->installTranslator(translator);
}

void setFontScale(qreal scale)
{
    s_fontScale = qBound<qreal>(0.8, scale, 1.6);
}

qreal fontScale()
{
    return s_fontScale;
}

int scaled(int px)
{
    return s_fontScale > 1.0 ? qRound(px * s_fontScale) : px;
}

ThemeMode cycleThemeMode()
{
    const ThemeMode current = themeMode();
    const ThemeMode next = current == ThemeMode::Dynamic      ? ThemeMode::Dark
        : current == ThemeMode::Dark                           ? ThemeMode::Light
        : current == ThemeMode::Light                          ? ThemeMode::HighContrast
                                                               : ThemeMode::Dynamic;
    setThemeMode(next);
    return next;
}

void applyTrackTheme(const Track &track)
{
    if (s_minimal)
        return; // the same for every song
    // Called from both trackChanged and artworkReady for the same
    // track: skip the analysis entirely on the duplicate call.
    const QString artworkKey = ArtworkCache::keyFor(track);
    if (s_haveLastArtworkKey && artworkKey == s_lastArtworkKey)
        return;

    QPixmap art = ArtworkCache::instance()->artworkFor(artworkKey, 64);
    if (art.isNull())
        art = coverFor(track, 64);

    // One 16x16 downscale serves both luminance (dark-mode choice) and
    // the vibrant-accent candidate scan (previously scaled twice).
    const QImage img = art.toImage().scaled(16, 16, Qt::IgnoreAspectRatio,
                                            Qt::SmoothTransformation);
    double luminance = 0.0;
    int count = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            luminance += 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF();
            ++count;
        }
    }
    const double meanLuminance = count > 0 ? luminance / count : 1.0;

    // Adaptive dark mode from the artwork's mean luminance: the window
    // backdrop is the blurred raw artwork, so this tracks how dark the
    // background actually renders. Dark covers get dark glass panels
    // with light text; bright covers keep the light sanded slabs.
    // Developer overrides for screenshot automation (see README).
    bool dark = meanLuminance < 0.40;
    // Pinned modes override the artwork-derived choice; the developer
    // screenshot overrides below still win over everything.
    if (themeMode() == ThemeMode::Dark || themeMode() == ThemeMode::HighContrast)
        dark = true;
    else if (themeMode() == ThemeMode::Light)
        dark = false;
    if (qEnvironmentVariableIsSet("MOODIFY_FORCE_DARK"))
        dark = true;
    else if (qEnvironmentVariableIsSet("MOODIFY_FORCE_LIGHT"))
        dark = false;

    const QColor accent = vibrantFromImage(img);
    const bool changed = dark != s_darkMode || (accent.isValid() && accent != s_accent);
    s_lastArtworkKey = artworkKey;
    s_haveLastArtworkKey = true;
    if (!changed)
        return;

    // Apply dark-mode + accent together with ONE stylesheet reparse
    // (setDarkMode()+setAccent() used to reparse/repolish twice when
    // both flipped, which is the common bright<->dark cover case).
    if (accent.isValid() && accent != s_accent) {
        s_accent = accent;
        recomputePalette(accent);
        qInfo() << "Theme accent:" << s_accent.name();
    }
    if (dark != s_darkMode) {
        s_darkMode = dark;
        qInfo() << "Theme dark mode:" << dark;
    }
    applyStyleSheet();
}

void roundClip(QWidget *widget, int radius)
{
    widget->setProperty(detail::kClipRadiusProperty, radius);
}

void roundPopup(QWidget *popup, int radius, bool roundTop)
{
    popup->setProperty(detail::kPopupRadiusProperty, radius);
    popup->setProperty(detail::kPopupRoundTopProperty, roundTop);
}

QStyle *createStyle()
{
    return new MoodifyStyle(QStyleFactory::create(QStringLiteral("Fusion")));
}

namespace detail {

StyleState styleState()
{
    StyleState state;
    state.accent = s_accent;
    state.darkMode = s_darkMode;
    state.surface = s_surface;
    state.content = s_content;
    state.card = s_card;
    state.hover = s_hover;
    return state;
}

} // namespace detail
QFont font(int pixelSize, QFont::Weight weight)
{
    // Cached: this is called 2-5x per paint in custom painters, and
    // constructing a QFont("Segoe UI") involves string allocation +
    // font-database matching every time.
    static QHash<quint64, QFont> cache;
    const int scaledPixelSize = qMax(6, int(std::round(pixelSize * s_fontScale)));
    const quint64 cacheKey = (quint64(quint32(scaledPixelSize)) << 16) | quint64(quint32(weight));
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    // Poppins matches the Android app's typeface (single weight
    // file there too; heavier weights are synthesized by Qt like
    // Android synthesizes them). Loaded from the bundled resource;
    // builds without the exe's resources (unit tests) fall back to
    // the platform UI font.
    static const bool bundledFontLoaded = [] {
        const QString path = QStringLiteral(":/fonts/poppins.ttf");
        const bool loaded = QFontDatabase::addApplicationFont(path) >= 0;
        if (!loaded && QFile::exists(path))
            qWarning() << "Theme: bundled Poppins font failed to load; using Segoe UI";
        return loaded;
    }();
    QFont f(bundledFontLoaded ? QStringLiteral("Poppins") : QStringLiteral("Segoe UI"));
    f.setStyleHint(QFont::SansSerif);
    f.setPixelSize(scaledPixelSize);
    f.setWeight(weight);
    while (cache.size() > 128)
        cache.remove(cache.begin().key());
    cache.insert(cacheKey, f);
    return f;
}

QEasingCurve easeOutQuint()
{
    return QEasingCurve(QEasingCurve::OutQuint);
}

QEasingCurve easeSnap()
{
    QEasingCurve curve(QEasingCurve::OutBack);
    curve.setOvershoot(1.15);
    return curve;
}

int scaledDuration(int fullMs, qreal from, qreal to)
{
    const qreal distance = qAbs(to - from);
    return qMax(1, int(fullMs * distance + 0.5));
}

namespace {

// Wheel-scroll smoother: accumulates wheel targets and glides the
// scrollbar to them instead of stepping instantly per notch. Wheel
// events that a child widget accepts (sliders, combos) never reach the
// viewport, so native behavior there is untouched; dragging the
// scrollbar cancels the glide immediately.
class SmoothScrollController final : public QObject
{
    Q_OBJECT
public:
    explicit SmoothScrollController(QScrollArea *area)
        : QObject(area)
        , m_area(area)
        , m_bar(area->verticalScrollBar())
        , m_animation(new QVariantAnimation(this))
    {
        m_animation->setEasingCurve(Theme::easeOutQuint());
        connect(m_animation, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value) {
                    const int target = value.toInt();
                    if (m_bar && m_bar->value() != target)
                        m_bar->setValue(target);
                });
        connect(m_bar, &QScrollBar::sliderPressed, this, [this] {
            m_animation->stop();
            m_target = m_bar->value();
        });
        area->viewport()->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_area->viewport() && event->type() == QEvent::Wheel && m_bar
            && m_bar->maximum() > m_bar->minimum()) {
            const auto *wheel = static_cast<QWheelEvent *>(event);
            const QPoint angle = wheel->angleDelta();
            const QPoint pixels = wheel->pixelDelta();
            if (qAbs(angle.x()) > qAbs(angle.y()) && pixels.y() == 0)
                return QObject::eventFilter(watched, event);

            int delta = pixels.y();
            if (delta == 0) {
                const int lineStep = QFontMetrics(m_area->viewport()->font()).height();
                delta = int(angle.y() / 120.0 * qMax(24, lineStep * 3));
            }
            if (delta == 0)
                return QObject::eventFilter(watched, event);

            if (m_animation->state() != QAbstractAnimation::Running)
                m_target = m_bar->value();
            m_target = qBound(m_bar->minimum(), m_target - delta, m_bar->maximum());

            const int from = m_bar->value();
            const int distance = qAbs(m_target - from);
            if (distance == 0)
                return true;
            m_animation->stop();
            m_animation->setDuration(qBound(80, int(distance * 0.55), 190));
            m_animation->setStartValue(from);
            m_animation->setEndValue(m_target);
            m_animation->start();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QScrollArea *m_area = nullptr;
    QScrollBar *m_bar = nullptr;
    QVariantAnimation *m_animation = nullptr;
    int m_target = 0;
};

} // namespace

void installSmoothScrolling(QScrollArea *area)
{
    if (!area || area->findChild<SmoothScrollController *>())
        return;
    new SmoothScrollController(area);
}
}

#include "Theme.moc"
