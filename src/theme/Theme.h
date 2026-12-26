#pragma once

#include <QColor>
#include <QEasingCurve>
#include <QFont>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QRectF>
#include <QString>

class QPainter;
class QScrollArea;
class QStyle;
class QWidget;

struct Track;



namespace Theme {

// The content card's frame, shared by the stylesheet and by roundClip()
// callers so a clipped page stays concentric with the card.
constexpr int kContentCardRadius = 24;
constexpr int kContentCardBorder = 1;
// Android grid-thumbnail radius (16dp); list thumbs use 10dp (CoverWidget default).
constexpr int kMediaRadius = 16;
// Android dialogs use the expressive extra-large shape (28dp).
constexpr int kModalCardRadius = 28;

QColor green();
QColor background();
QColor surface();
QColor card();
QColor hover();
QColor muted();
QColor text();

// Sanded-glass panels (Sidebar / ContentCard / PlayerBar) are light
// frosted slabs, so custom-painted widgets on them need dark text/icons
// while the same widgets on dark surfaces (right panel, menus, popovers)
// keep the light theme colors. panelText/panelMuted resolve by walking
// the widget's ancestors; the nearest recognized surface wins.
bool onSandedGlass(const QWidget *widget);
QColor panelText(const QWidget *widget);
QColor panelMuted(const QWidget *widget);

// Adaptive dark mode: when the dynamic backdrop (blurred cover art of
// the current track) is dark, the panels switch from light sanded
// glass to dark glass with light text. Decided per track from the
// artwork's mean luminance in applyTrackTheme(); while active,
// onSandedGlass() always returns false so custom painters flip too.
bool darkMode();
void setDarkMode(bool dark);
// Theme for the state before any artwork exists: the window paints the dark
// idle backdrop, so the panels use dark glass with light text (unless Light
// is pinned). Without this the light sanded slabs sat on a dark backdrop and
// came out mid-grey under low-contrast text.
void applyIdleTheme();

// User-selectable theme mode (persisted): Dynamic follows the current
// artwork's luminance per track; Dark/Light pin the palette (the
// "pure dark" mode ignores artwork). Cycled by the title-bar button.
enum class ThemeMode { Dynamic, Dark, Light, HighContrast };
ThemeMode themeMode();
void setThemeMode(ThemeMode mode);
ThemeMode cycleThemeMode();
// High-contrast palette (part of ThemeMode::HighContrast): opaque black
// surfaces with white text for maximum legibility.
bool highContrast();
// The Minimal theme (Settings, under Developer mode; off without it). While
// on it replaces the theme mode, which is kept and returns when it is off.
bool minimal();
// Persists the choice. Turning it off leaves the track theme to the caller
// (applyTrackTheme / applyIdleTheme).
void setMinimal(bool on);
// Reads the saved choice; call once before the first stylesheet.
void loadMinimal();
// Row highlight of the Minimal theme: nothing at rest.
QColor minimalRowFill(bool hovered, bool selected);
// Solid fill of a pop-up menu or floating card in the Minimal theme.
QColor menuSurface();
// The corner radius to paint: Minimal tightens every rounded shape.
int corner(int regular);
// Glyph on the player's round play button (white in Minimal, accent otherwise).
QColor playGlyph();
// UI font scaling (Settings -> Display): scales Theme::font() pixel
// sizes. Persisted by callers under moodify/fontScale.
// (Re)installs the UI translator for a language code ("" = follow the
// system locale; "en"/unknown = no translator, source strings shown).
// Safe to call live: the previous translator is removed first.
void loadUiLanguage(const QString &code);

void setFontScale(qreal scale);
qreal fontScale();
// A height or width that holds text, grown with the font size.
int scaled(int px);


void applyTrackTheme(const Track &track);
void setAccent(const QColor &accent);
QColor accent();
// The accent lightened for fills that sit on dark glass; the stylesheet maps
// #1ED760 to this, so C++ painting never hardcodes that green.
QColor accentBright();

QString styleSheet();
// App style: Fusion, plus rounded popup windows (see roundPopup).
QStyle *createStyle();
// Opt a Qt::Popup top-level widget into rounded corners. Call before it is
// first shown; never set Qt::WA_TranslucentBackground on a popup instead.
// roundTop = false keeps the top corners square (attached dropdowns).
void roundPopup(QWidget *popup, int radius, bool roundTop = true);
// Clip an in-window widget (a full-bleed page or video) to a rounded rect so
// it stays concentric with a rounded parent: pass parent radius - border.
void roundClip(QWidget *widget, int radius);

QIcon icon(const QString &name, const QColor &color = QColor(Qt::white), int size = 20);
QPixmap iconPixmap(const QString &name, const QColor &color = QColor(Qt::white), int size = 20);

QPixmap cover(const QString &key, const QColor &color1, const QColor &color2, int size);
QPixmap coverFor(const Track &track, int size);

// Immersive lyric backdrops (ivLyrics-style): the track artwork, heavily
// blurred and shaded so white lyric text stays readable over it.
// artworkBackdrop() returns an empty image for a null artwork image;
// callers keep their plain-colour fallback for that case. Fetch the
// artwork with coverFor() on the UI thread (its cache is not
// synchronized), convert with toImage() there, and hand the QImage to
// this function: creating pixmaps off the UI thread is a crash vector,
// QImages are safe everywhere. This function only does the multi-pass
// smoothing, so it is safe, and intended, to run off the UI thread.
// paintBackdropBlobs() layers three large, slow-drifting radial colour
// glows (screen-blended, from the track's palette) over a backdrop;
// `t` is seconds. Callers repaint on a gated timer while visible.
QImage artworkBackdrop(const QImage &artwork, const QSize &targetSize);
void paintBackdropBlobs(QPainter &painter, const QRectF &rect, const QColor &color1,
                        const QColor &color2, qreal t);
QPixmap avatar(const QString &name, const QColor &color1, const QColor &color2, int size);

// Keyboard focus indicator, shared by every custom-painted focusable widget.
// The ring uses the panel text colour so it keeps contrast on both the light
// sanded slabs and the dark glass. Show it only when the focus came from the
// keyboard (isKeyboardFocusReason), never after a mouse click.
void paintFocusRing(QPainter *painter, const QWidget *widget, const QRectF &rect, qreal radius);
inline bool isKeyboardFocusReason(Qt::FocusReason reason)
{
    return reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason
        || reason == Qt::ShortcutFocusReason;
}

QFont font(int pixelSize, QFont::Weight weight = QFont::Normal);
QString initials(const QString &text);

// Shared motion language (the "snap" feel): short, fast-starting curves
// that settle with a long gentle tail instead of stopping abruptly.
// easeOutQuint is the workhorse for hovers/fades; easeSnap adds a small
// spring overshoot for controls that should feel like they click into
// place. scaledDuration keeps interruptible animations (hover in/out,
// toggle flips) at constant velocity: reversing halfway takes half the
// time instead of restarting the full duration from a standstill.
QEasingCurve easeOutQuint();
QEasingCurve easeSnap();
int scaledDuration(int fullMs, qreal from, qreal to);

// Opt-in smooth wheel scrolling for a QScrollArea: wheel notches are
// accumulated and the scrollbar glides to the target (180 ms) instead of
// jumping a fixed step per notch. Install once per scroll area; safe to
// call more than once (later calls are no-ops).
void installSmoothScrolling(QScrollArea *area);

}
