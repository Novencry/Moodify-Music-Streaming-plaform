#include "Theme.h"
#include "Theme_p.h"

#include <QString>

// The Minimal theme: one flat background, one raised sheet for the page, no
// glass, outlines or gradients, and a single accent. Cover art is the only
// strong colour on screen.
namespace Theme::detail {

namespace {
// Appended last, so it overrides the glass rules of the base stylesheet.
const char *kMinimalSheet = R"QSS(
QFrame#Sidebar, QFrame#RightPanel, QFrame#PlayerBar {
    background: transparent;
    border: 1px solid transparent;
}
QFrame#ContentCard {
    background: @sheet;
    border: 1px solid transparent;
}
QWidget#PlayerBarNowPlaying, QFrame#SidebarHeaderChip {
    background: transparent;
    border: 1px solid transparent;
}
QLabel { color: @text; }
QLabel#SectionTitle { color: @text; font-size: 19px; font-weight: 600; }
QLabel#PageTitle, QLineEdit#PageTitle { color: @text; font-size: 30px; font-weight: 600; }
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
    background: @raised;
    border: 1px solid transparent;
}
QFrame#Card:hover { background: @hover; }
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
QLineEdit:hover, QComboBox:hover, QFrame#EqCard QComboBox:hover {
    background: @hover;
    border-color: transparent;
}
QLineEdit:focus, QLineEdit#GlobalSearch:focus {
    background: @raised;
    border: 1px solid @accent;
}
QLineEdit#GlobalSearch[dropdownOpen="true"] {
    background: @raised;
    border: 1px solid @accent;
    border-bottom: none;
}
QPushButton { font-weight: 500; }
QPushButton[chip="true"] {
    background-color: @raised;
    border: none;
    color: @muted;
}
QPushButton[chip="true"]:hover { background-color: @hover; color: @text; }
QPushButton[chip="true"]:checked { background-color: @text; color: @base; }
QPushButton#OutlinePill, QFrame#EqCard QPushButton#OutlinePill,
QPushButton#ModalCancel {
    background: @raised;
    border: 1px solid transparent;
    color: @text;
}
QPushButton#OutlinePill:hover, QFrame#EqCard QPushButton#OutlinePill:hover,
QPushButton#ModalCancel:hover {
    background: @hover;
    border-color: transparent;
}
QPushButton#GreenPill, QPushButton#ModalPrimary { font-weight: 600; }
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
QFrame#ModalCard QLineEdit, QDialog QLineEdit,
QFrame#ModalCard QPushButton#ModalCancel, QDialog QPushButton#ModalCancel {
    background: @hover;
}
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
    background: @hover;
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
    fill("@raised", kMinimalRaised);
    fill("@hover", kMinimalHover);
    fill("@line", kMinimalLine);
    fill("@text", kMinimalText);
    fill("@muted", kMinimalMuted);
    fill("@accent", kMinimalAccent);
    return qss;
}

} // namespace Theme::detail
