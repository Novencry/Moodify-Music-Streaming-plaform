#include "Theme.h"
#include "Theme_p.h"

#include <QColor>
#include <QRegularExpression>
#include <QString>

namespace Theme {
namespace {
const char *kStyleSheet = R"QSS(
QWidget {
    color: #F5F5F7;
    font-family: "Poppins", "Segoe UI", "Inter", "Helvetica Neue", Arial;
    font-size: 13px;
}
QMainWindow, QWidget#RootWindow, QWidget#TitleBar {
    background: transparent;
}
QFrame#Sidebar {
    background-color: rgba(26, 26, 36, 102);
    border-radius: 24px;
    border: 1px solid rgba(255, 255, 255, 130);
}
QFrame#RightPanel {
    background-color: rgba(26, 26, 36, 102);
    border-radius: 24px;
    border: 1px solid rgba(255, 255, 255, 110);
}
QFrame#ContentCard {
    background-color: rgba(22, 22, 30, 102);
}
QFrame#PlayerBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 rgba(255, 255, 255, 128), stop:0.45 rgba(255, 255, 255, 108), stop:1 rgba(255, 255, 255, 92));
    border: 1px solid rgba(255, 255, 255, 140);
    border-radius: 32px;
}
QWidget#PlayerBarNowPlaying {
    background-color: rgba(0, 0, 0, 55);
    border: 1px solid rgba(255, 255, 255, 36);
    border-radius: 20px;
}
QFrame#PlayerBar QLabel {
    color: #FFFFFF;
    background: transparent;
}
QFrame#PlayerBar QLabel#MutedLabel {
    color: rgba(255, 255, 255, 165);
}
QFrame#PlayerBar QLabel#SmallMuted {
    color: rgba(255, 255, 255, 185);
    font-size: 11px;
}
QFrame#PlayerBar QToolButton#IconButton:hover,
QFrame#PlayerBar QToolButton:hover {
    background-color: rgba(255, 255, 255, 28);
}
QFrame#PlayerBar QSlider::groove:horizontal {
    height: 4px;
    background: rgba(255, 255, 255, 55);
    border-radius: 2px;
}
QFrame#PlayerBar QSlider::sub-page:horizontal {
    background: #1DB954;
    border-radius: 2px;
}
QFrame#PlayerBar QSlider::handle:horizontal {
    background: #1DB954;
    border: none;
    width: 10px;
    margin: -3px 0;
    border-radius: 5px;
}
QFrame#PlayerBar QSlider::handle:horizontal:hover {
    background: #1DB954;
    border: none;
}
QFrame#SidebarHeaderChip {
    background-color: rgba(255, 255, 255, 26);
    border: 1px solid rgba(255, 255, 255, 64);
    border-radius: 16px;
}
QPushButton#SidebarCreate {
    background: transparent;
    border: none;
    border-radius: 16px;
    padding: 12px 16px;
    color: #EDEDF2;
    font-weight: 600;
    text-align: left;
}
QPushButton#SidebarCreate:hover {
    background-color: rgba(255, 255, 255, 18);
}
QFrame#Card {
    background-color: rgba(34, 34, 44, 208);
    border-radius: 16px;
    border: 1px solid rgba(255, 255, 255, 44);
}
QFrame#Card:hover {
    background-color: rgba(58, 58, 74, 235);
}
QFrame#SettingRow {
    background: rgba(255, 255, 255, 13);
    border-bottom: 1px solid rgba(255, 255, 255, 22);
}
QLabel#SettingSectionTitle {
    color: #1DB954;
}
QLabel {
    background: transparent;
    color: #F5F5F7;
}
QLabel#PanelTitle { font-size: 20px; font-weight: 700; }
QLabel#CardTitle { font-size: 14px; font-weight: 700; }
QPushButton#FollowPill {
    background: transparent;
    border: 1px solid rgba(255, 255, 255, 110);
    border-radius: 14px;
    padding: 0 14px;
    font-size: 12px;
    font-weight: 700;
}
QPushButton#FollowPill:hover { border-color: #FFFFFF; }
QPushButton#TextLink {
    background: transparent;
    border: none;
    padding: 0;
    font-size: 12px;
    font-weight: 700;
    color: rgba(255, 255, 255, 165);
}
QPushButton#TextLink:hover { color: #FFFFFF; }
QLabel#SectionTitle {
    font-size: 22px;
    font-weight: 700;
    color: #FFFFFF;
}
QLabel#MutedLabel {
    color: #A7A7B3;
}
QLabel#SmallMuted {
    color: #A7A7B3;
    font-size: 11px;
}
QLabel#Badge {
    background-color: rgba(255, 255, 255, 20);
    border-radius: 9px;
    padding: 3px 8px;
    font-size: 10px;
    font-weight: 700;
    color: #EDEDF2;
}
QLabel#NotificationBadge {
    background-color: #1DB954;
    color: #FFFFFF;
    border-radius: 8px;
    font-size: 9px;
    font-weight: 700;
    padding: 1px 5px;
}
QLineEdit {
    background-color: rgba(255, 255, 255, 24);
    border: 1px solid rgba(255, 255, 255, 34);
    border-radius: 16px;
    padding: 10px 16px;
    color: #F5F5F7;
    placeholder-text-color: rgba(255, 255, 255, 130);
    selection-background-color: #1DB954;
    selection-color: #FFFFFF;
}
QLineEdit:focus {
    border: 1px solid #1DB954;
}
QLineEdit#SidebarSearch {
    border-radius: 12px;
    padding: 8px 12px;
    font-size: 12px;
}
QPushButton {
    background: transparent;
    border: none;
    border-radius: 12px;
    padding: 8px 14px;
    color: #C9C9D1;
    font-weight: 600;
}
QPushButton:hover {
    color: #FFFFFF;
    background-color: rgba(255, 255, 255, 16);
}
QPushButton:pressed {
    background-color: rgba(255, 255, 255, 26);
}
QPushButton:checked {
    color: #FFFFFF;
}
QPushButton[chip="true"] {
    background-color: rgba(255, 255, 255, 20);
    color: #EDEDF2;
    border-radius: 16px;
    padding: 7px 14px;
    font-weight: 500;
}
QPushButton[chip="true"]:hover {
    background-color: rgba(255, 255, 255, 34);
}
QPushButton[chip="true"]:checked {
    background-color: #FFFFFF;
    color: #111111;
}
QPushButton#GreenPill {
    background-color: #1DB954;
    color: #FFFFFF;
    border-radius: 20px;
    padding: 10px 24px;
    font-weight: 700;
    font-size: 14px;
}
QPushButton#GreenPill:hover {
    background-color: #1ED760;
}
QPushButton#OutlinePill {
    border: 1px solid rgba(255, 255, 255, 44);
    border-radius: 18px;
    padding: 8px 18px;
    color: #F5F5F7;
}
QPushButton#OutlinePill:hover {
    border-color: #FFFFFF;
    background: rgba(255, 255, 255, 16);
}
QPushButton#IconButton, QToolButton#IconButton {
    background: transparent;
    border-radius: 18px;
    padding: 6px;
}
QPushButton#IconButton[compactIcon="true"], QToolButton#IconButton[compactIcon="true"] {
    border-radius: 14px;
}
QPushButton#IconButton:hover, QToolButton#IconButton:hover {
    background-color: rgba(255, 255, 255, 18);
}
QPushButton#IconButton:checked, QToolButton#IconButton:checked {
    background-color: rgba(255, 255, 255, 28);
}
QPushButton#Segment {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 20px;
    padding: 6px 14px;
    color: rgba(255, 255, 255, 170);
    font-weight: 600;
}
QPushButton#Segment:hover {
    background-color: rgba(255, 255, 255, 28);
    color: #FFFFFF;
}
QPushButton#Segment:pressed {
    background-color: rgba(255, 255, 255, 45);
}
QPushButton#Segment:checked {
    background-color: #FFFFFF;
    border: none;
    border-radius: 20px;
    color: #14141A;
}
QToolButton {
    background: transparent;
    border: none;
    border-radius: 14px;
    padding: 6px;
}
QToolButton:hover {
    background-color: rgba(255, 255, 255, 18);
}
QToolButton::menu-indicator {
    image: none;
}
QComboBox {
    background-color: rgba(255, 255, 255, 22);
    border: 1px solid rgba(255, 255, 255, 34);
    border-radius: 12px;
    padding: 8px 14px;
    color: #F5F5F7;
    min-height: 18px;
}
QComboBox:hover {
    border-color: rgba(255, 255, 255, 70);
}
QComboBox::drop-down {
    border: none;
    width: 20px;
}
QComboBoxPrivateContainer {
    background-color: #22222C;
    border: 1px solid rgba(255, 255, 255, 32);
}
QComboBox QAbstractItemView {
    background: transparent;
    border: none;
    padding: 4px;
    outline: none;
    color: #F5F5F7;
}
QComboBox QAbstractItemView::item {
    min-height: 28px;
    padding: 0 10px;
    border: none;
    border-radius: 5px;
}
QComboBox QAbstractItemView::item:hover, QComboBox QAbstractItemView::item:selected {
    background-color: rgba(255, 255, 255, 28);
    color: #F5F5F7;
}
QSlider::groove:horizontal {
    height: 4px;
    background: rgba(255, 255, 255, 55);
    border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background: #1DB954;
    border-radius: 2px;
}
QSlider::handle:horizontal {
    background: rgba(255, 255, 255, 230);
    border: 1px solid rgba(0, 0, 0, 80);
    width: 11px;
    margin: -5px 0;
    border-radius: 6px;
}
QSlider::handle:horizontal:hover {
    background: #1DB954;
    border-color: #1DB954;
}
QSlider#VolumeSlider::sub-page:horizontal {
    background: #1DB954;
}
QScrollArea {
    background: transparent;
    border: none;
}
QScrollArea > QWidget > QWidget {
    background: transparent;
}
QScrollBar:vertical {
    background: transparent;
    width: 8px;
    margin: 0;
}
QScrollBar::handle:vertical {
    background: rgba(255, 255, 255, 70);
    min-height: 30px;
    border-radius: 4px;
}
QScrollBar::handle:vertical:hover {
    background: rgba(255, 255, 255, 150);
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0;
}
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: transparent;
}
QScrollBar:horizontal {
    background: transparent;
    height: 8px;
    margin: 0;
}
QScrollBar::handle:horizontal {
    background: rgba(255, 255, 255, 70);
    min-width: 30px;
    border-radius: 4px;
}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    width: 0;
}
QMenu {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #3B3B4A, stop:1 #1E1E28);
    border: 1px solid rgba(255, 255, 255, 64);
    padding: 8px;
    min-width: 240px;
}
QMenu::item {
    padding: 10px 36px 10px 14px;
    border-radius: 12px;
    color: #F5F5F7;
}
QMenu::item:selected {
    background-color: rgba(255, 255, 255, 28);
}
QMenu::item:pressed {
    background-color: rgba(255, 255, 255, 45);
}
QMenu::item:disabled {
    color: #8A8A96;
}
QMenu::separator {
    height: 1px;
    background: rgba(255, 255, 255, 22);
    margin: 4px 8px;
}
QMenu::indicator {
    width: 14px;
    height: 14px;
}
QTableView {
    background: transparent;
    border: none;
    gridline-color: transparent;
    selection-background-color: transparent;
    alternate-background-color: transparent;
}
QTableView::item {
    border: none;
    padding: 0;
}
QHeaderView::section {
    background: transparent;
    color: #9A9AA5;
    border: none;
    border-bottom: 1px solid rgba(255, 255, 255, 22);
    padding: 6px 8px;
    font-weight: 500;
}
QListWidget {
    background: transparent;
    border: none;
    outline: none;
}
QListWidget::item {
    border: none;
}
QListWidget::item:selected {
    background: transparent;
}
QToolTip {
    background-color: rgba(34, 34, 44, 250);
    color: #F5F5F7;
    border: 1px solid rgba(255, 255, 255, 56);
    border-radius: 12px;
    padding: 8px 12px;
}
QFrame#CreateMenuDivider {
    background-color: rgba(255, 255, 255, 28);
    border: none;
    max-height: 1px;
    margin: 6px 12px;
}
QFrame#ModalCard {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #363642, stop:1 #1E1E28);
    border: 1px solid rgba(255, 255, 255, 48);
}
QPushButton#ModalPrimary {
    background-color: #1DB954;
    color: #FFFFFF;
    border: none;
    border-radius: 18px;
    padding: 8px 18px;
    font-weight: 700;
}
QPushButton#ModalPrimary:hover {
    background-color: #1ED760;
}
QPushButton#ModalCancel {
    background-color: rgba(255, 255, 255, 16);
    border: 1px solid rgba(255, 255, 255, 36);
    border-radius: 18px;
    padding: 8px 18px;
    color: #F5F5F7;
    font-weight: 600;
}
QPushButton#ModalCancel:hover {
    background-color: rgba(255, 255, 255, 28);
}
QPushButton#PlayButton {
    background-color: #1DB954;
    border: none;
    border-radius: 20px;
    padding: 0;
}
QPushButton#PlayButton:hover {
    background-color: #1ED760;
}
QPushButton#PlayButton:pressed {
    background-color: #1DB954;
}
QDialog {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #262633, stop:1 #1B1B24);
}
QMessageBox {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #262633, stop:1 #1B1B24);
}
QHeaderView {
    background: transparent;
    border: none;
}
QTableCornerButton::section {
    background: transparent;
    border: none;
}
QPushButton#HeroPlay {
    background-color: #1DB954;
    border: none;
    border-radius: 28px;
    padding: 0;
}
QPushButton#HeroPlay:hover, QFrame#ContentCard QPushButton#HeroPlay:hover {
    background-color: #1ED760;
}
QLabel#AccentLink {
    color: #1DB954;
    font-weight: 600;
}
QCheckBox {
    color: #F5F5F7;
    spacing: 8px;
}
QCheckBox::indicator {
    width: 16px;
    height: 16px;
    border-radius: 4px;
    border: 1px solid rgba(255, 255, 255, 70);
    background: transparent;
}
QCheckBox::indicator:checked {
    background-color: #1DB954;
    border-color: #1DB954;
}
)QSS";

static QString cssColor(const QColor &color)
{
    if (color.alpha() >= 255)
        return color.name();
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

} // namespace
QString styleSheet()
{
    const detail::StyleState palette = detail::styleState();
    QString qss = QString::fromLatin1(kStyleSheet);
    qss.replace(QLatin1String("#1DB954"), palette.accent.name());
    qss.replace(QLatin1String("#1ED760"), accentBright().name());
    qss += QStringLiteral(
               "QMenu { border-radius: %1px; }"
               "QComboBoxPrivateContainer { border-radius: %2px; }"
               "QFrame#ModalCard { border-radius: %3px; }"
               "QFrame#ContentCard { border: %4px solid rgba(255, 255, 255, 120);"
               " border-radius: %5px; }"
               "QFrame#VideoFrame { background-color: #000000; border-radius: %6px; }")
               .arg(corner(detail::kMenuRadius)).arg(corner(detail::kComboPopupRadius)).arg(corner(kModalCardRadius))
               .arg(kContentCardBorder).arg(corner(kContentCardRadius)).arg(corner(kMediaRadius));

    // Liquid-glass panels: vertical gradient (lighter specular top edge
    // fading down) over the translucent accent-tinted base colors.
    const auto glassGradient = [](const QColor &base) {
        // Android glass specular: a bright top edge (Haze shader glass
        // specularIntensity 0.32) over the ~20% tint, so panels read as
        // frosted glass over the blurred backdrop instead of flat slabs.
        QColor top = base.lighter(142);
        top.setAlpha(qMin(255, base.alpha() + 46));
        return QStringLiteral(
                   "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2)")
            .arg(cssColor(top), cssColor(base));
    };
    // Sanded glass (reference style): a strong white tint is laid over the
    // dark glass so the sidebar / content panel / player bar read as light
    // frosted slabs standing out from the backdrop, while the right panel
    // stays dark glass. Text inside the light slabs is dark (scoped QSS
    // below + Theme::panelText()/panelMuted() for custom painters).
    const auto sandedGradient = [](int top, int mid, int bottom) {
        return QStringLiteral(
                   "qlineargradient(x1:0, y1:0, x2:0, y2:1, "
                   "stop:0 rgba(255, 255, 255, %1), "
                   "stop:0.45 rgba(255, 255, 255, %2), "
                   "stop:1 rgba(255, 255, 255, %3))")
            .arg(top).arg(mid).arg(bottom);
    };
    qss += QStringLiteral(
               "QFrame#Sidebar { background: %1; }"
               "QFrame#RightPanel { background: %2; }"
               "QFrame#ContentCard { background: %3; }"
               "QFrame#Card { background: %4; }"
               "QFrame#Card:hover { background: %5; }")
               .arg(palette.darkMode ? glassGradient(palette.surface) : sandedGradient(111, 99, 84),
                    glassGradient(palette.surface),
                    palette.darkMode ? glassGradient(palette.content) : sandedGradient(90, 77, 63),
                    glassGradient(palette.card), glassGradient(palette.hover));

    // Dark text/controls scoped to the sanded-glass panels (they are light
    // slabs now). The right panel, menus and dialogs keep the dark-glass
    // values above. Counter-rules at the end restore white text where it
    // sits on artwork/dark capsules inside the light panels: playlist
    // headers (objectName PageHeader) and the player bar's inset
    // now-playing pill.
    // In dark mode this whole block is skipped: the base stylesheet's
    // dark-glass/light-text values apply to every panel instead.
    if (!palette.darkMode) {
    qss += QStringLiteral(
               "QFrame#Sidebar QLabel, QFrame#ContentCard QLabel,"
               " QFrame#PlayerBar QLabel { color: #1E1E24; }"
               "QFrame#Sidebar QLabel#MutedLabel,"
               " QFrame#Sidebar QLabel#SmallMuted,"
               " QFrame#ContentCard QLabel#MutedLabel,"
               " QFrame#ContentCard QLabel#SmallMuted,"
               " QFrame#PlayerBar QLabel#MutedLabel,"
               " QFrame#PlayerBar QLabel#SmallMuted {"
               " color: rgba(30, 30, 36, 168); }"
               "QFrame#ContentCard QLabel#SectionTitle { color: #14141A; }"
               "QFrame#ContentCard QLabel#SettingSectionTitle { color: #1DB954; }"
               "QFrame#ContentCard QLabel#Badge {"
               " background-color: rgba(0, 0, 0, 16); color: #26262E; }"
               "QFrame#Sidebar QPushButton, QFrame#ContentCard QPushButton,"
               " QFrame#PlayerBar QPushButton, QFrame#PlayerBar QToolButton {"
               " color: #26262E; }"
               "QFrame#Sidebar QPushButton:hover, QFrame#ContentCard QPushButton:hover,"
               " QFrame#PlayerBar QPushButton#IconButton:hover,"
               " QFrame#PlayerBar QToolButton:hover {"
               " background-color: rgba(0, 0, 0, 20); }"
               "QFrame#Sidebar QPushButton#SidebarCreate { color: #26262E; }"
               "QFrame#Sidebar QPushButton#SidebarCreate:hover {"
               " background-color: rgba(0, 0, 0, 16); }"
               "QFrame#Sidebar QToolButton:checked {"
               " background-color: rgba(0, 0, 0, 28); }"
               "QFrame#Sidebar QPushButton[chip=\"true\"],"
               " QFrame#ContentCard QPushButton[chip=\"true\"] {"
               " background-color: rgba(255, 255, 255, 110);"
               " border: 1px solid rgba(0, 0, 0, 30); color: #26262E; }"
               "QFrame#Sidebar QPushButton[chip=\"true\"]:checked,"
               " QFrame#ContentCard QPushButton[chip=\"true\"]:checked {"
               " background-color: #1D1D1F; color: #FFFFFF; }"
               // Segmented control buttons on the light card (track and
               // pill highlights are painted by SegmentedTrack /
               // SegmentButton; these rules only carry font/color).
               "QFrame#ContentCard QPushButton#Segment {"
               " color: rgba(30, 30, 36, 165); }"
               "QFrame#ContentCard QPushButton#Segment:hover {"
               " background-color: rgba(255, 255, 255, 95); color: #14141A; }"
               "QFrame#ContentCard QPushButton#Segment:pressed {"
               " background-color: rgba(255, 255, 255, 150); }"
               // Selected segment: raised frosted-white pill with fully
               // rounded ends and a specular edge (player-bar capsule).
               "QFrame#ContentCard QPushButton#Segment:checked {"
               " background-color: #FFFFFF;"
               " border: none;"
               " border-radius: 20px;"
               " color: #14141A; }"
               "QFrame#ContentCard QPushButton#GreenPill,"
               " QFrame#ContentCard QPushButton#PlayButton,"
               " QFrame#Sidebar QPushButton#GreenPill { color: #FFFFFF; }"
               "QFrame#ContentCard QPushButton#OutlinePill {"
               " border: 1px solid rgba(0, 0, 0, 42); color: #26262E; }"
               "QFrame#Sidebar QFrame#SidebarHeaderChip {"
               " background-color: rgba(255, 255, 255, 120);"
               " border: 1px solid rgba(0, 0, 0, 26); }"
               "QFrame#Sidebar QLineEdit, QFrame#ContentCard QLineEdit {"
               " background-color: rgba(255, 255, 255, 125);"
               " border: 1px solid rgba(0, 0, 0, 30);"
               " color: #1E1E24; placeholder-text-color: rgba(30, 30, 36, 150); }"
               "QFrame#Sidebar QComboBox, QFrame#ContentCard QComboBox {"
               " background-color: rgba(255, 255, 255, 115);"
               " border: 1px solid rgba(0, 0, 0, 30); color: #26262E; }"
               "QFrame#ContentCard QCheckBox { color: #26262E; }"
               "QFrame#ContentCard QFrame#SettingRow {"
               " background: rgba(255, 255, 255, 90);"
               " border-bottom: 1px solid rgba(0, 0, 0, 18); }"
               "QFrame#PlayerBar QSlider::groove:horizontal {"
               " background: rgba(0, 0, 0, 42); }"
               "QFrame#Sidebar QScrollBar::handle:vertical,"
               " QFrame#ContentCard QScrollBar::handle:vertical {"
               " background-color: rgba(0, 0, 0, 85); }"
               "QFrame#Sidebar QScrollBar::handle:vertical:hover,"
               " QFrame#ContentCard QScrollBar::handle:vertical:hover {"
               " background-color: rgba(0, 0, 0, 125); }"
               // Counter-rules (must stay last): white text on artwork
               // headers and on the dark inset now-playing capsule.
               "QWidget#PageHeader QLabel { color: #FFFFFF; }"
               "QWidget#PageHeader QLabel#MutedLabel { color: rgba(255, 255, 255, 195); }"
               "QWidget#PlayerBarNowPlaying QLabel { color: #FFFFFF; }"
               "QWidget#PlayerBarNowPlaying QLabel#MutedLabel {"
               " color: rgba(255, 255, 255, 195); }"
               "QWidget#PlayerBarNowPlaying QPushButton,"
               " QWidget#PlayerBarNowPlaying QToolButton { color: #FFFFFF; }");
    }

    if (palette.darkMode) {
        // Player bar in dark glass (the base rule is the light sanded
        // gradient; labels/sliders already use light colors there).
        // Android's glass bars tint at ~0.20-0.42 over a blurred backdrop;
        // the window backdrop here is already blurred artwork, so the bar
        // only needs a translucent tint (bright specular top stop) for the
        // color to show through as frosted glass, like the panels.
        qss += QStringLiteral(
                   "QFrame#PlayerBar {"
                   " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                   " stop:0 rgba(64, 66, 84, 150), stop:0.5 rgba(38, 40, 54, 168),"
                   " stop:1 rgba(24, 24, 34, 188));"
                   " border: 1px solid rgba(255, 255, 255, 120); }"
                   "QFrame#PlayerBar QSlider::groove:horizontal {"
                   " background: rgba(255, 255, 255, 55); }");
    }

    // Global search bar: the same frosted glass as the panels (sanded
    // white tint on light backdrops, accent-tinted dark glass otherwise),
    // as a pill. The history popup is flush-mounted below it, so the
    // open state must end at the popup's top color ("seam"): the closed
    // gradient's bottom stop, the open bar's flat fill and the popup's
    // painted top stop (CountryChartsManager) are all the seam color,
    // which keeps bar+popup reading as one continuous sheet. The popup
    // itself is a translucent top-level window painted by
    // SearchHistoryPopup, so its QSS background stays transparent.
    {
        QString searchQss;
        if (!palette.darkMode) {
            searchQss = QStringLiteral(
                "QLineEdit#GlobalSearch {"
                " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                " stop:0 rgba(255, 255, 255, 216), stop:1 rgba(255, 255, 255, 205));"
                " border: 1px solid rgba(255, 255, 255, 120);"
                " border-radius: 20px;"
                " padding: 9px 16px;"
                " color: #1E1E24;"
                " placeholder-text-color: rgba(30, 30, 36, 150);"
                " selection-background-color: #1DB954;"
                " selection-color: #FFFFFF;"
                " font-size: 13px; }"
                "QLineEdit#GlobalSearch:focus {"
                " border: 1px solid #1DB954;"
                " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                " stop:0 rgba(255, 255, 255, 228), stop:1 rgba(255, 255, 255, 216)); }"
                "QLineEdit#GlobalSearch[dropdownOpen=\"true\"] {"
                " background: rgba(255, 255, 255, 205);"
                " border: 1px solid #1DB954;"
                " border-bottom: none;"
                " border-bottom-width: 0px;"
                " border-bottom-left-radius: 0px;"
                " border-bottom-right-radius: 0px; }"
                "QListView#SearchCompleterPopup {"
                " background: transparent; border: none; padding: 6px;"
                " outline: none; color: #1E1E24; }"
                "QListView#SearchCompleterPopup::item {"
                " border: none; padding: 0; color: #1E1E24; }"
                "QListView#SearchCompleterPopup::item:selected {"
                " background: transparent; color: #1E1E24; }"
                "QListView#SearchCompleterPopup QScrollBar::handle:vertical {"
                " background: rgba(0, 0, 0, 70); }"
                "QListView#SearchCompleterPopup QScrollBar::handle:vertical:hover {"
                " background: rgba(0, 0, 0, 120); }");
        } else {
            QColor seam = palette.surface;
            seam.setAlpha(238);
            QColor top = palette.surface;
            top.setAlpha(248);
            QColor focusSeam = palette.surface;
            focusSeam.setAlpha(242);
            searchQss = QStringLiteral(
                            "QLineEdit#GlobalSearch {"
                            " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                            " stop:0 %1, stop:1 %2);"
                            " border: 1px solid rgba(255, 255, 255, 110);"
                            " border-radius: 20px;"
                            " padding: 9px 16px;"
                            " color: #F5F5F7;"
                            " placeholder-text-color: rgba(255, 255, 255, 150);"
                            " selection-background-color: #1DB954;"
                            " selection-color: #FFFFFF;"
                            " font-size: 13px; }"
                            "QLineEdit#GlobalSearch:focus {"
                            " border: 1px solid #1DB954;"
                            " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                            " stop:0 %3, stop:1 %4); }"
                            "QLineEdit#GlobalSearch[dropdownOpen=\"true\"] {"
                            " background: %2;"
                            " border: 1px solid #1DB954;"
                            " border-bottom: none;"
                            " border-bottom-width: 0px;"
                            " border-bottom-left-radius: 0px;"
                            " border-bottom-right-radius: 0px; }"
                            "QListView#SearchCompleterPopup {"
                            " background: transparent; border: none; padding: 6px;"
                            " outline: none; color: #F5F5F7; }"
                            "QListView#SearchCompleterPopup::item {"
                            " border: none; padding: 0; color: #F5F5F7; }"
                            "QListView#SearchCompleterPopup::item:selected {"
                            " background: transparent; color: #F5F5F7; }"
                            "QListView#SearchCompleterPopup QScrollBar::handle:vertical {"
                            " background: rgba(255, 255, 255, 80); }"
                            "QListView#SearchCompleterPopup QScrollBar::handle:vertical:hover {"
                            " background: rgba(255, 255, 255, 140); }")
                            .arg(cssColor(top), cssColor(seam), cssColor(focusSeam),
                                 cssColor(focusSeam));
        }
        searchQss.replace(QLatin1String("#1DB954"), palette.accent.name());
        qss += searchQss;
    }

    // Table header: static white-grey frosted band (not tinted by the
    // dynamic accent), specular top edge, fading down into the card,
    // with dark grey labels.
    qss += QStringLiteral(
               "QFrame#ContentCard QHeaderView::section {"
               " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
               " stop:0 rgba(255, 255, 255, 180),"
               " stop:0.55 rgba(255, 255, 255, 110),"
               " stop:1 rgba(255, 255, 255, 55));"
               " color: #34343C;"
               " border: none; border-top: 1px solid rgba(255, 255, 255, 210);"
               " border-bottom: 1px solid rgba(0, 0, 0, 28);"
               " padding: 6px 10px; font-weight: 600; font-size: 12px; }");

    // Equalizer page card: a near-black glass panel (like the reference
    // equalizer popovers) sitting inside the content card. Appended last
    // so its light-on-dark controls win over the sanded-glass
    // ContentCard rules above in light mode; in dark mode these are the
    // regular card values.
    qss += QStringLiteral(
               "QFrame#EqCard {"
               " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
               " stop:0 rgba(54, 54, 66, 244), stop:1 rgba(28, 28, 38, 248));"
               " border: 1px solid rgba(255, 255, 255, 64);"
               " border-radius: 24px; }"
               "QFrame#EqCard QLabel { color: #F5F5F7; background: transparent; }"
               "QFrame#EqCard QLabel#MutedLabel, QFrame#EqCard QLabel#SmallMuted {"
               " color: rgba(255, 255, 255, 165); }"
               "QFrame#EqCard QLabel#EqBandsChip {"
               " background-color: rgba(255, 255, 255, 28);"
               " border: 1px solid rgba(255, 255, 255, 40);"
               " border-radius: 10px; padding: 7px 12px;"
               " color: #F5F5F7; font-weight: 600; }"
               "QFrame#EqCard QComboBox {"
               " background-color: rgba(255, 255, 255, 28);"
               " border: 1px solid rgba(255, 255, 255, 40);"
               " border-radius: 10px; padding: 7px 12px;"
               " color: #F5F5F7; min-height: 18px; }"
               "QFrame#EqCard QComboBox:hover { border-color: rgba(255, 255, 255, 84); }"
               "QFrame#EqCard QComboBox::drop-down { border: none; width: 20px; }"
               "QFrame#EqCard QPushButton#OutlinePill {"
               " background: transparent;"
               " border: 1px solid rgba(255, 255, 255, 44);"
               " border-radius: 18px; padding: 8px 18px; color: #F5F5F7; }"
               "QFrame#EqCard QPushButton#OutlinePill:hover {"
               " border-color: #FFFFFF; background: rgba(255, 255, 255, 16); }"
               "QFrame#EqCard QToolButton#IconButton:hover {"
               " background-color: rgba(255, 255, 255, 24); }");
    if (minimal())
        qss += detail::minimalStyleSheet();
    // Qt drops a whole gradient whose stops are comma separated, with no warning.
    Q_ASSERT_X(!qss.contains(QRegularExpression(QStringLiteral("stop:\\s*[0-9.]+\\s*,"))),
               "Theme::styleSheet", "write gradient stops as \"stop:0 color\", without a comma");
    // Widgets take their size from here, not from setFont(): scale it here.
    if (!qFuzzyCompare(fontScale(), 1.0)) {
        static const QRegularExpression size(QStringLiteral("font-size:\\s*(\\d+)px"));
        QString scaled;
        qsizetype from = 0;
        for (auto it = size.globalMatch(qss); it.hasNext();) {
            const QRegularExpressionMatch match = it.next();
            scaled += qss.mid(from, match.capturedStart() - from)
                + QStringLiteral("font-size: %1px").arg(qRound(match.captured(1).toInt() * fontScale()));
            from = match.capturedEnd();
        }
        qss = scaled + qss.mid(from);
    }
    return qss;
}

}
