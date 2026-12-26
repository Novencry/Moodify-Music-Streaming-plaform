#include "Theme.h"
#include "Theme_p.h"

#include <QString>

// The Minimal theme, modelled on the Spotify desktop page: a black window,
// three dark panels, tight corners, white buttons, and green only for things
// that are on. Cover art is the only strong colour on screen.
namespace Theme::detail {

namespace {
// Appended last, so it overrides the glass rules of the base stylesheet.
const char *kMinimalSheet = R"QSS(
QFrame#PlayerBar {
    background: transparent;
    border: 1px solid transparent;
}
QFrame#Sidebar, QFrame#RightPanel {
    background: @sheet;
    border: 1px solid transparent;
    border-radius: 8px;
}
QFrame#ContentCard {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 @card, stop:0.4 @sheet);
    border: 1px solid transparent;
}
/* Qt drops a radius over half the button (31 px), which squares the hover. */
QPushButton#IconButton, QToolButton#IconButton { border-radius: 15px; }
QToolButton#IconButton[homeButton="true"] {
    background: @card;
    border-radius: 20px;
}
QToolButton#IconButton[homeButton="true"]:hover { background: @raised; }
QWidget#PlayerBarNowPlaying, QFrame#SidebarHeaderChip {
    background: transparent;
    border: 1px solid transparent;
}
QLabel { color: @text; }
QLabel#SectionTitle { color: @text; font-size: 20px; font-weight: 700; }
QLabel#PageTitle, QLineEdit#PageTitle { color: @text; font-size: 32px; font-weight: 700; }
QLabel#SettingSectionTitle, QFrame#ContentCard QLabel#SettingSectionTitle {
    color: @text;
    font-size: 17px;
    font-weight: 600;
}
QLabel#MutedLabel, QLabel#SmallMuted,
QFrame#PlayerBar QLabel#MutedLabel, QFrame#PlayerBar QLabel#SmallMuted {
    color: @muted;
}
QFrame#Card, QFrame#EqCard {
    background: @card;
    border: 1px solid transparent;
    border-radius: 8px;
}
QFrame#Card:hover { background: @raised; }
QFrame#Card[plainList="true"], QFrame#Card[plainList="true"]:hover { background: transparent; }
QFrame#SettingRow {
    background: transparent;
    border: none;
    border-bottom: 1px solid @line;
}
QFrame#CreateMenuDivider { background-color: @line; }
QLineEdit, QLineEdit#GlobalSearch, QComboBox,
QFrame#EqCard QComboBox, QFrame#EqCard QLabel#EqBandsChip {
    background: @raised;
    border: 1px solid transparent;
    color: @text;
    placeholder-text-color: @muted;
}
QLineEdit#GlobalSearch { background: @card; }
QLineEdit:hover, QComboBox:hover, QFrame#EqCard QComboBox:hover {
    background: @hover;
    border-color: transparent;
}
QLineEdit:focus, QLineEdit#GlobalSearch:focus {
    background: @raised;
    border: 1px solid @text;
}
QLineEdit#GlobalSearch[dropdownOpen="true"] {
    background: @raised;
    border: 1px solid @text;
    border-bottom: none;
}
QPushButton { font-weight: 500; }
QPushButton[chip="true"] {
    background-color: @raised;
    border: none;
    color: @text;
}
QPushButton[chip="true"]:hover { background-color: @hover; color: @text; }
QPushButton[chip="true"]:checked { background-color: @text; color: @base; }
/* The same radius limit squares an outlined pill at 18 px. */
QPushButton#OutlinePill, QFrame#EqCard QPushButton#OutlinePill, QDialog QPushButton {
    background: transparent;
    border: 1px solid #7C7C7C;
    border-radius: 15px;
    color: @text;
}
QPushButton#OutlinePill[iconOnly="true"] {
    border-color: transparent;
    padding: 10px;
}
QDialog QPushButton:disabled { border-color: @line; color: #6A6A6A; }
QPushButton#ModalCancel {
    background: transparent;
    border: 1px solid transparent;
    color: @text;
}
QPushButton#OutlinePill:hover, QFrame#EqCard QPushButton#OutlinePill:hover,
QDialog QPushButton:hover, QPushButton#ModalCancel:hover {
    background: transparent;
    border-color: @text;
}
QPushButton#GreenPill, QPushButton#ModalPrimary, QPushButton#PlayButton, QPushButton#HeroPlay {
    background: @text;
    color: @base;
}
QPushButton#GreenPill:hover, QPushButton#ModalPrimary:hover, QPushButton#PlayButton:hover,
QPushButton#HeroPlay:hover, QFrame#ContentCard QPushButton#HeroPlay:hover {
    background: #E6E6E6;
}
QMenu, QComboBoxPrivateContainer, QToolTip {
    background: @raised;
    border: 1px solid @line;
}
QMenu::item:selected, QMenu::item:pressed,
QComboBox QAbstractItemView::item:hover, QComboBox QAbstractItemView::item:selected {
    background-color: @hover;
}
QMenu::separator { background: @line; }
QFrame#ModalCard, QDialog, QMessageBox {
    background: @raised;
    border: 1px solid transparent;
}
QFrame#ModalCard QLineEdit, QDialog QLineEdit, QDialog QTextEdit {
    background: @hover;
    border: 1px solid transparent;
    border-radius: 4px;
    padding: 8px 12px;
}
QLineEdit, QTextEdit { selection-background-color: #5E5E5E; selection-color: @text; }
QProgressBar { background: @hover; border: none; border-radius: 2px; }
QProgressBar::chunk { background: @text; border-radius: 2px; }
QFrame#ContentCard QHeaderView::section {
    background: transparent;
    color: @muted;
    border: none;
    border-bottom: 1px solid @line;
    font-weight: 500;
}
QScrollBar::handle:vertical, QScrollBar::handle:horizontal {
    background: @hover;
}
QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover {
    background: @muted;
}
QSlider::groove:horizontal, QFrame#PlayerBar QSlider::groove:horizontal {
    background: #4D4D4D;
}
QSlider::sub-page:horizontal, QFrame#PlayerBar QSlider::sub-page:horizontal,
QSlider#VolumeSlider::sub-page:horizontal {
    background: @text;
}
QSlider::sub-page:horizontal:hover, QFrame#PlayerBar QSlider::sub-page:horizontal:hover,
QSlider#VolumeSlider::sub-page:horizontal:hover {
    background: @accent;
}
QSlider::handle:horizontal, QFrame#PlayerBar QSlider::handle:horizontal {
    background: @text;
    border: none;
}
)QSS";
} // namespace

QString minimalStyleSheet()
{
    QString qss = QString::fromLatin1(kMinimalSheet);
    const auto fill = [&qss](const char *token, const QColor &color) {
        qss.replace(QLatin1String(token), color.name());
    };
    fill("@base", kMinimalBase);
    fill("@sheet", kMinimalSheetColor);
    fill("@card", kMinimalCard);
    fill("@raised", kMinimalRaised);
    fill("@hover", kMinimalHover);
    fill("@line", kMinimalLine);
    fill("@text", kMinimalText);
    fill("@muted", kMinimalMuted);
    fill("@accent", kMinimalAccent);
    return qss;
}

} // namespace Theme::detail
