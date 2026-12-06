#include "Theme.h"

#include "ArtworkCache.h"
#include "Track.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QSvgRenderer>
#include <QVector>
#include <QtMath>

#include <algorithm>


using namespace moodify;
namespace {

const char *kStyleSheet = R"QSS(
QWidget {
    color: #F5F5F7;
    font-family: "Segoe UI", "Inter", "Helvetica Neue", Arial;
    font-size: 13px;
}
QMainWindow, QWidget#RootWindow, QWidget#TitleBar {
    background: transparent;
}
QFrame#Sidebar, QFrame#RightPanel {
    background-color: rgba(26, 26, 36, 102);
    border-radius: 20px;
    border: 1px solid rgba(255, 255, 255, 44);
}
QFrame#ContentCard {
    background-color: rgba(22, 22, 30, 102);
    border-radius: 20px;
    border: 1px solid rgba(255, 255, 255, 36);
}
QFrame#PlayerBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0, rgba(58, 58, 74, 118), stop:1, rgba(20, 20, 28, 108));
    border: 1px solid rgba(255, 255, 255, 52);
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
    border: 1px solid rgba(255, 255, 255, 52);
    border-radius: 14px;
}
QPushButton#SidebarCreate {
    background: transparent;
    border: none;
    border-radius: 12px;
    padding: 10px 12px;
    color: #EDEDF2;
    font-weight: 600;
    text-align: left;
}
QPushButton#SidebarCreate:hover {
    background-color: rgba(255, 255, 255, 18);
}
QFrame#Card {
    background-color: rgba(34, 34, 44, 208);
    border-radius: 14px;
    border: 1px solid rgba(255, 255, 255, 34);
}
QFrame#Card:hover {
    background-color: rgba(58, 58, 74, 235);
}
QFrame#SettingRow {
    background: transparent;
    border-bottom: 1px solid rgba(255, 255, 255, 22);
}
QFrame#Segmented {
    background-color: rgba(255, 255, 255, 18);
    border: 1px solid rgba(255, 255, 255, 28);
    border-radius: 16px;
}
QLabel {
    background: transparent;
    color: #F5F5F7;
}
QLabel#SectionTitle {
    font-size: 22px;
    font-weight: 700;
    color: #FFFFFF;
}
QLabel#PageTitle {
    font-size: 30px;
    font-weight: 800;
}
QLabel#Muted, QLabel#MutedLabel {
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
QLabel#GreenBadge {
    background-color: #1DB954;
    color: #FFFFFF;
    border-radius: 9px;
    padding: 3px 8px;
    font-size: 10px;
    font-weight: 700;
}
QLineEdit {
    background-color: rgba(255, 255, 255, 24);
    border: 1px solid rgba(255, 255, 255, 34);
    border-radius: 12px;
    padding: 8px 14px;
    color: #F5F5F7;
    placeholder-text-color: rgba(255, 255, 255, 130);
    selection-background-color: #1DB954;
    selection-color: #FFFFFF;
}
QLineEdit:focus {
    border: 1px solid #1DB954;
}
QLineEdit#GlobalSearch {
    background-color: rgba(255, 255, 255, 28);
    border-radius: 12px;
    padding: 9px 16px;
    font-size: 13px;
}
QLineEdit#SidebarSearch {
    border-radius: 6px;
    padding: 6px 10px;
    font-size: 12px;
}
QPushButton {
    background: transparent;
    border: none;
    border-radius: 10px;
    padding: 6px 10px;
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
    border-radius: 14px;
    padding: 5px 12px;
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
    border-radius: 18px;
    padding: 10px 22px;
    font-weight: 700;
    font-size: 14px;
}
QPushButton#GreenPill:hover {
    background-color: #1ED760;
}
QPushButton#OutlinePill {
    border: 1px solid rgba(255, 255, 255, 44);
    border-radius: 16px;
    padding: 7px 16px;
    color: #F5F5F7;
}
QPushButton#OutlinePill:hover {
    border-color: #FFFFFF;
    background: rgba(255, 255, 255, 16);
}
QPushButton#IconButton, QToolButton#IconButton {
    background: transparent;
    border-radius: 16px;
    padding: 6px;
}
QPushButton#IconButton:hover, QToolButton#IconButton:hover {
    background-color: rgba(255, 255, 255, 18);
}
QPushButton#Segment {
    border-radius: 14px;
    padding: 6px 14px;
    color: #A7A7B3;
    font-weight: 600;
}
QPushButton#Segment:checked {
    background-color: #FFFFFF;
    color: #111111;
}
QToolButton {
    background: transparent;
    border: none;
    border-radius: 16px;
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
    border-radius: 10px;
    padding: 7px 12px;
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
QComboBox QAbstractItemView {
    background-color: rgba(34, 34, 44, 150);
    border: 1px solid rgba(255, 255, 255, 32);
    border-radius: 10px;
    selection-background-color: rgba(255, 255, 255, 28);
    padding: 4px;
    outline: none;
    color: #F5F5F7;
}
QListView#SearchCompleterPopup {
    background-color: rgba(34, 34, 44, 150);
    border: 1px solid #1DB954;
    border-top: none;
    border-radius: 0px 0px 12px 12px;
    padding: 6px;
    outline: none;
    color: #F5F5F7;
}
QLineEdit#GlobalSearch[dropdownOpen="true"] {
    background-color: rgba(34, 34, 44, 150);
    border: 1px solid #1DB954;
    border-bottom: none;
    border-bottom-left-radius: 0px;
    border-bottom-right-radius: 0px;
}
QListView#SearchCompleterPopup::item {
    border: none;
    padding: 0;
    color: #F5F5F7;
}
QListView#SearchCompleterPopup::item:selected {
    background: transparent;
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
    border-radius: 5px;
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
    border-radius: 5px;
}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    width: 0;
}
QMenu {
    background-color: rgba(34, 34, 44, 150);
    border: 1px solid rgba(255, 255, 255, 32);
    border-radius: 12px;
    padding: 4px;
}
QMenu::item {
    padding: 8px 30px 8px 12px;
    border-radius: 8px;
    color: #F5F5F7;
}
QMenu::item:selected {
    background-color: rgba(255, 255, 255, 28);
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
    border: 1px solid rgba(255, 255, 255, 40);
    padding: 5px;
}
QFrame#CreateMenuDivider {
    background-color: rgba(255, 255, 255, 28);
    border: none;
    max-height: 1px;
    margin: 6px 12px;
}
QFrame#ModalCard {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0, rgba(54, 54, 66, 244), stop:1, rgba(30, 30, 40, 244));
    border: 1px solid rgba(255, 255, 255, 48);
    border-radius: 18px;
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
QPushButton#ModalDestructive {
    background-color: #FA2D48;
    color: #FFFFFF;
    border: none;
    border-radius: 18px;
    padding: 8px 18px;
    font-weight: 700;
}
QPushButton#ModalDestructive:hover {
    background-color: #FF3755;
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
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0, #262633, stop:1, #1B1B24);
}
QMessageBox {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0, #262633, stop:1, #1B1B24);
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

const QHash<QString, QString> &svgIcons()
{
    static const QHash<QString, QString> icons = [] {
        QHash<QString, QString> map;
        const QString open = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>");
        const QString close = QStringLiteral("</svg>");
        auto add = [&](const QString &name, const QString &body) {
            map.insert(name, open + body + close);
        };

        add(QStringLiteral("home"),
            QStringLiteral("<path fill='%1' d='M12 3 2.5 11h2.8v9h5.1v-6h3.2v6h5.1v-9h2.8z'/>"));
        add(QStringLiteral("search"),
            QStringLiteral("<circle cx='10.5' cy='10.5' r='6.3' fill='none' stroke='%1' stroke-width='1.9'/>"
                           "<path d='M15.4 15.4 21 21' stroke='%1' stroke-width='1.9' stroke-linecap='round'/>"));
        add(QStringLiteral("library"),
            QStringLiteral("<path fill='%1' d='M3 4h3v16H3zM8.5 4h3v16h-3zM14 5.2l3-.8 4 15.1-3 .8z'/>"));
        add(QStringLiteral("plus"),
            QStringLiteral("<path fill='%1' d='M11 4h2v7h7v2h-7v7h-2v-7H4v-2h7z'/>"));
        add(QStringLiteral("minus"),
            QStringLiteral("<path fill='%1' d='M4 11h16v2H4z'/>"));
        add(QStringLiteral("check"),
            QStringLiteral("<path d='M4.5 12.5 9.5 17.5 19.5 6.5' fill='none' stroke='%1' stroke-width='2.2' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("chevron-left"),
            QStringLiteral("<path d='M15 4 7 12l8 8' fill='none' stroke='%1' stroke-width='2.2' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("chevron-right"),
            QStringLiteral("<path d='M9 4l8 8-8 8' fill='none' stroke='%1' stroke-width='2.2' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("chevron-down"),
            QStringLiteral("<path d='M5 9l7 7 7-7' fill='none' stroke='%1' stroke-width='2.1' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("bell"),
            QStringLiteral("<path d='M12 3a6 6 0 0 0-6 6v4l-2 4h16l-2-4V9a6 6 0 0 0-6-6z' fill='none' "
                           "stroke='%1' stroke-width='1.7' stroke-linejoin='round'/>"
                           "<path d='M9.6 19a2.4 2.4 0 0 0 4.8 0' fill='none' stroke='%1' stroke-width='1.7'/>"));
        add(QStringLiteral("friends"),
            QStringLiteral("<circle cx='9' cy='8' r='3' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M3.5 19.5c0-3 2.5-5 5.5-5s5.5 2 5.5 5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<circle cx='17' cy='9' r='2.2' fill='none' stroke='%1' stroke-width='1.6'/>"
                           "<path d='M15.5 14.2c2.7.2 4.5 2 4.5 4.8' fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("user"),
            QStringLiteral("<circle cx='12' cy='8' r='4' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path d='M4 21c0-4 3.6-6.5 8-6.5S20 17 20 21' fill='none' stroke='%1' stroke-width='1.8'/>"));
        add(QStringLiteral("shuffle"),
            QStringLiteral("<path d='M3 7h3.4c4.2 0 6.2 10 10.2 10H20M3 17h3.4c1.8 0 3.2-1.9 4.6-4M20 7h-3.4c-1.8 0-3.2 1.9-4.6 4' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"
                           "<path d='M17 4l3 3-3 3M17 14l3 3-3 3' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("prev"),
            QStringLiteral("<path fill='%1' d='M6 5h2v14H6zM19 5v14L9 12z'/>"));
        add(QStringLiteral("next"),
            QStringLiteral("<path fill='%1' d='M16 5h2v14h-2zM5 5v14l10-7z'/>"));
        add(QStringLiteral("play"),
            QStringLiteral("<path fill='%1' d='M8 5v14l11-7z'/>"));
        add(QStringLiteral("pause"),
            QStringLiteral("<path fill='%1' d='M6.5 5h4v14h-4zM13.5 5h4v14h-4z'/>"));
        add(QStringLiteral("repeat"),
            QStringLiteral("<path d='M17 4l3 3-3 3M20 7H8a4 4 0 0 0-4 4M7 20l-3-3 3-3M4 17h12a4 4 0 0 0 4-4' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("repeat-one"),
            QStringLiteral("<path d='M17 4l3 3-3 3M20 7H8a4 4 0 0 0-4 4M7 20l-3-3 3-3M4 17h12a4 4 0 0 0 4-4' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"
                           "<path fill='%1' d='M11 10h1.5v5H11zm.75-1.6a1 1 0 1 1 0 2 1 1 0 0 1 0-2z'/>"));
        add(QStringLiteral("heart"),
            QStringLiteral("<path d='M12 20s-7.5-4.6-7.5-10A4.2 4.2 0 0 1 12 7a4.2 4.2 0 0 1 7.5 3c0 5.4-7.5 10-7.5 10z' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linejoin='round'/>"));
        add(QStringLiteral("heart-filled"),
            QStringLiteral("<path d='M12 20s-7.5-4.6-7.5-10A4.2 4.2 0 0 1 12 7a4.2 4.2 0 0 1 7.5 3c0 5.4-7.5 10-7.5 10z' fill='%1'/>"));
        add(QStringLiteral("more"),
            QStringLiteral("<circle cx='5' cy='12' r='1.8' fill='%1'/><circle cx='12' cy='12' r='1.8' fill='%1'/>"
                           "<circle cx='19' cy='12' r='1.8' fill='%1'/>"));
        add(QStringLiteral("queue"),
            QStringLiteral("<path stroke='%1' stroke-width='1.8' stroke-linecap='round' d='M4 6h10M4 12h10M4 18h7'/>"
                           "<path fill='%1' d='M17 10v8.2a2.3 2.3 0 1 1-1.6-2.2V8l5-1v7.2a2.3 2.3 0 1 1-1.6-2.2V7.4z'/>"));
        add(QStringLiteral("mic"),
            QStringLiteral("<rect x='9' y='3' width='6' height='11' rx='3' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path d='M5.5 11a6.5 6.5 0 0 0 13 0M12 17.5V21M8.5 21h7' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round'/>"));
        add(QStringLiteral("device"),
            QStringLiteral("<rect x='3' y='4' width='18' height='12' rx='2' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path d='M9 20h6M12 16v4' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"));
        add(QStringLiteral("volume"),
            QStringLiteral("<path fill='%1' d='M4 9h3l4-3.5v13L7 15H4z'/>"
                           "<path d='M14.5 8.5a5 5 0 0 1 0 7M17.2 6a8.5 8.5 0 0 1 0 12' fill='none' stroke='%1' "
                           "stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("mute"),
            QStringLiteral("<path fill='%1' d='M4 9h3l4-3.5v13L7 15H4z'/>"
                           "<path d='M14.5 9.5l5 5M19.5 9.5l-5 5' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"));
        add(QStringLiteral("fullscreen"),
            QStringLiteral("<path d='M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5' fill='none' stroke='%1' "
                           "stroke-width='1.9' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("minimize"),
            QStringLiteral("<path d='M5 12h14' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("maximize"),
            QStringLiteral("<rect x='5' y='5' width='14' height='14' fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("restore"),
            QStringLiteral("<rect x='5' y='8' width='11' height='11' fill='none' stroke='%1' stroke-width='1.6'/>"
                           "<path d='M8 8V5h11v11h-3' fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("close"),
            QStringLiteral("<path d='M6 6l12 12M18 6 6 18' stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("pin"),
            QStringLiteral("<path d='M9 3h6l-1 6 4 4v2h-5v6h-2v-6H6v-2l4-4z' fill='%1'/>"));
        add(QStringLiteral("clock"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M12 7v5.5l3.5 2' fill='none' stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("music"),
            QStringLiteral("<path fill='%1' d='M9 18.5a2.8 2.8 0 1 1-1.6-2.5V5.5L20 3v13.2a2.8 2.8 0 1 1-1.6-2.5V6.4L9 8.2z'/>"));
        add(QStringLiteral("sliders"),
            QStringLiteral("<path d='M4 21v-7M4 10V3M12 21v-9M12 8V3M20 21v-5M20 12V3M1 14h6M9 8h6M17 16h6' "
                           "fill='none' stroke='%1' stroke-width='2' stroke-linecap='round'/>"));
        add(QStringLiteral("external"),
            QStringLiteral("<path d='M14 4h6v6M20 4l-9 9' fill='none' stroke='%1' stroke-width='1.7' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"
                           "<path d='M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5' fill='none' "
                           "stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("folder"),
            QStringLiteral("<path d='M3 5a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v11a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z' fill='%1'/>"));
        add(QStringLiteral("sparkles"),
            QStringLiteral("<path d='M11 3l1.7 5L18 9.7l-5.3 1.7L11 16.5l-1.7-5.1L4 9.7l5.3-1.7z' fill='%1'/>"
                           "<path d='M18.5 14.5l.8 2.2 2.2.8-2.2.8-.8 2.2-.8-2.2-2.2-.8 2.2-.8z' fill='%1'/>"));
        add(QStringLiteral("trash"),
            QStringLiteral("<path d='M4 7h16M9 7V4h6v3M6.5 7l1 13h9l1-13M10 11v5M14 11v5' fill='none' stroke='%1' "
                           "stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("download"),
            QStringLiteral("<path d='M12 3v11M7.5 10.5 12 15l4.5-4.5M4 18v2h16v-2' fill='none' stroke='%1' "
                           "stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("spotify"),
            QStringLiteral("<circle cx='12' cy='12' r='10' fill='%1'/>"
                           "<path d='M7 9.2c3.8-1.1 7.4-.7 10 1M7.6 12.4c3-.8 5.8-.5 7.9.9M8.2 15.4c2.3-.6 4.4-.3 6 .8' "
                           "fill='none' stroke='#000000' stroke-width='1.6' stroke-linecap='round'/>"));
        return map;
    }();
    return icons;
}

}

namespace Theme {

// iTunes/Apple-style default accent; replaced by the dynamic artwork
// accent in setAccent() as soon as a track plays.
static QColor s_accent = QColor(0xFA, 0x2D, 0x48);
// Dark liquid-glass palette: translucent neutral-dark surfaces tinted by
// the dynamic accent (see setAccent), light text on top.
static QColor s_surface = QColor(30, 30, 36, 102);
static QColor s_content = QColor(24, 24, 30, 102);
static QColor s_card = QColor(42, 42, 50, 102);
static QColor s_hover = QColor(64, 64, 74, 138);
static QColor s_text = QColor(0xF5, 0xF5, 0xF7);
static QColor s_muted = QColor(0xA7, 0xA7, 0xB3);

static QColor mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor(int(a.red() + (b.red() - a.red()) * t),
                  int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t),
                  int(a.alpha() + (b.alpha() - a.alpha()) * t));
}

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



static QColor vibrantFromPixmap(const QPixmap &art)
{
    if (art.isNull())
        return s_accent;
    const QImage image = art.toImage().scaled(16, 16, Qt::IgnoreAspectRatio,
                                              Qt::SmoothTransformation);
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

}

namespace Theme {

QColor green() { return s_accent; }
QColor accent() { return s_accent; }
QColor background() { return QColor(0x12, 0x12, 0x1A); }
QColor surface() { return s_surface; }
QColor card() { return s_card; }
QColor hover() { return s_hover; }
QColor muted() { return s_muted; }
QColor text() { return s_text; }

void setAccent(const QColor &accent)
{
    if (!accent.isValid())
        return;
    s_accent = accent;
    const QColor darkBase(0x1E, 0x1E, 0x24);
    auto glass = [](const QColor &color, int alpha) {
        QColor result = color;
        result.setAlpha(alpha);
        return result;
    };
    // ~40% opacity glass: panels are frosted glass over the blurred
    // artwork backdrop, so the artwork tints strongly through them.
    s_surface = glass(mix(darkBase, accent, 0.08), 102);
    s_content = glass(mix(darkBase, accent, 0.05), 102);
    s_card = glass(mix(darkBase, accent, 0.04), 102);
    s_hover = glass(mix(QColor(0x3E, 0x3E, 0x48), accent, 0.10), 138);
    qInfo() << "Theme accent:" << s_accent.name();
    if (QApplication *app = qobject_cast<QApplication *>(QCoreApplication::instance()))
        app->setStyleSheet(styleSheet());
}
void applyTrackTheme(const Track &track)
{
    QPixmap art = ArtworkCache::instance()->artworkFor(ArtworkCache::keyFor(track), 64);
    if (art.isNull())
        art = coverFor(track, 64);
    setAccent(vibrantFromPixmap(art));
}

QString styleSheet()
{
    QString qss = QString::fromLatin1(kStyleSheet);
    qss.replace(QLatin1String("#1DB954"), s_accent.name());
    qss.replace(QLatin1String("#1ED760"), s_accent.lighter(118).name());


    // Liquid-glass panels: vertical gradient (lighter specular top edge
    // fading down) over the translucent accent-tinted base colors.
    const auto glassGradient = [](const QColor &base) {
        QColor top = base.lighter(118);
        top.setAlpha(qMin(255, base.alpha() + 16));
        return QStringLiteral(
                   "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0, %1, stop:1, %2)")
            .arg(cssColor(top), cssColor(base));
    };
    qss += QStringLiteral(
               "QFrame#Sidebar, QFrame#RightPanel { background: %1; }"
               "QFrame#ContentCard { background: %2; }"
               "QFrame#Card { background: %3; }"
               "QFrame#Card:hover { background: %4; }"
               // Sidebar as a light frosted slab (reference style), lighter
               // than the dark content/right panels.
               "QFrame#Sidebar { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
               "stop:0, rgba(255, 255, 255, 64), stop:1, rgba(255, 255, 255, 36)); "
               "border: 1px solid rgba(255, 255, 255, 70); border-radius: 24px; }")
               .arg(glassGradient(s_surface), glassGradient(s_content),
                    glassGradient(s_card), glassGradient(s_hover));
    return qss;
}

QFont font(int pixelSize, QFont::Weight weight)
{
    QFont f(QStringLiteral("Segoe UI"));
    f.setStyleHint(QFont::SansSerif);
    f.setPixelSize(pixelSize);
    f.setWeight(weight);
    return f;
}

QPixmap iconPixmap(const QString &name, const QColor &color, int size)
{
    static QHash<QString, QPixmap> cache;
    const QString cacheKey = name + QLatin1Char('|') + color.name(QColor::HexArgb)
        + QLatin1Char('|') + QString::number(size);
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    const auto &icons = svgIcons();
    const auto it = icons.constFind(name);
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    if (it != icons.constEnd()) {
        QString svg = it.value();
        svg.replace(QStringLiteral("%1"), color.name(QColor::HexRgb));
        QSvgRenderer renderer(svg.toUtf8());
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        renderer.render(&painter, QRectF(0, 0, size, size));
    }
    if (cache.size() > 512)
        cache.clear();
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

QIcon icon(const QString &name, const QColor &color, int size)
{
    return QIcon(iconPixmap(name, color, size));
}

QString initials(const QString &text)
{
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString result;
    for (const QString &word : words) {
        if (word.isEmpty())
            continue;
        const QChar c = word.at(0);
        if (c.isLetterOrNumber()) {
            result.append(c.toUpper());
            if (result.size() == 2)
                break;
        }
    }
    if (result.isEmpty() && !text.isEmpty())
        result = text.left(1).toUpper();
    return result;
}

namespace {





int quantizeCoverSize(int size)
{
    static const int buckets[] = {16, 24, 32, 40, 48, 56, 64, 80, 96, 128,
                                  160, 192, 224, 256, 320, 384, 512};
    for (const int bucket : buckets) {
        if (size <= bucket)
            return bucket;
    }
    return 512;
}

}

QPixmap cover(const QString &key, const QColor &color1, const QColor &color2, int requestedSize)
{
    const int size = quantizeCoverSize(qMax(1, requestedSize));

    if (const QPixmap artwork = ArtworkCache::instance()->artworkFor(key, size);
        !artwork.isNull())
        return artwork;

    static QHash<QString, QPixmap> cache;
    const QString cacheKey = key + QLatin1Char('|') + color1.name() + QLatin1Char('|')
        + color2.name() + QLatin1Char('|') + QString::number(size);
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const QRectF rect(0, 0, size, size);
    QLinearGradient gradient(0, 0, size, size);
    gradient.setColorAt(0.0, color1);
    gradient.setColorAt(1.0, color2);
    painter.fillRect(rect, gradient);

    const uint seed = uint(qHash(key));
    const int variant = int(seed % 5u);
    painter.save();
    if (variant == 0) {
        painter.setBrush(QColor(255, 255, 255, 34));
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(QPointF(size * 0.78, size * 0.22), size * 0.34, size * 0.34);
        painter.setBrush(QColor(0, 0, 0, 46));
        painter.drawEllipse(QPointF(size * 0.18, size * 0.82), size * 0.30, size * 0.30);
    } else if (variant == 1) {
        painter.translate(size * 0.5, size * 0.5);
        painter.rotate(45);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 20));
        for (int i = -4; i <= 4; ++i)
            painter.drawRoundedRect(QRectF(i * size * 0.16 - size * 0.035, -size, size * 0.07, size * 2),
                                   size * 0.03, size * 0.03);
    } else if (variant == 2) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(255, 255, 255, 38), qMax(1.0, size * 0.012)));
        for (int i = 1; i <= 5; ++i)
            painter.drawEllipse(QPointF(size * 0.52, size * 0.46), size * 0.08 * i, size * 0.08 * i);
    } else if (variant == 3) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 46));
        const int bars = 9;
        const qreal barWidth = size * 0.055;
        const qreal gap = size * 0.035;
        const qreal total = bars * barWidth + (bars - 1) * gap;
        qreal x = (size - total) / 2.0;
        for (int i = 0; i < bars; ++i) {
            const qreal h = size * (0.10 + 0.055 * ((seed >> (i * 3)) & 0x7));
            painter.drawRoundedRect(QRectF(x, size * 0.82 - h, barWidth, h), barWidth / 2, barWidth / 2);
            x += barWidth + gap;
        }
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 28));
        painter.translate(size * 0.62, size * 0.38);
        painter.rotate(-18);
        painter.drawRoundedRect(QRectF(-size * 0.22, -size * 0.22, size * 0.44, size * 0.44),
                               size * 0.08, size * 0.08);
        painter.setBrush(QColor(0, 0, 0, 40));
        painter.drawRoundedRect(QRectF(-size * 0.10, -size * 0.10, size * 0.44, size * 0.44),
                               size * 0.08, size * 0.08);
    }
    painter.restore();

    QRadialGradient glow(QPointF(size * 0.28, size * 0.2), size * 0.9);
    glow.setColorAt(0.0, QColor(255, 255, 255, 36));
    glow.setColorAt(1.0, QColor(0, 0, 0, 0));
    painter.fillRect(rect, glow);

    const QString text = initials(key);
    if (!text.isEmpty()) {
        QFont f = font(qMax(12, int(size * 0.19)), QFont::Black);
        painter.setFont(f);
        painter.setPen(QColor(255, 255, 255, 220));
        const QFontMetrics metrics(f);
        const int textWidth = metrics.horizontalAdvance(text);
        painter.drawText(QPointF(size - textWidth - size * 0.08, size - size * 0.08), text);
    }

    if (cache.size() > 256)
        cache.clear();
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

QPixmap coverFor(const Track &track, int size)
{
    return cover(ArtworkCache::keyFor(track),
                 track.color1.isValid() ? track.color1 : QColor(0x28, 0x28, 0x28),
                 track.color2.isValid() ? track.color2 : QColor(0x53, 0x53, 0x53), size);
}

QPixmap avatar(const QString &name, const QColor &color1, const QColor &color2, int size)
{
    static QHash<QString, QPixmap> cache;
    const QString cacheKey = name + QLatin1Char('|') + color1.name() + QLatin1Char('|')
        + color2.name() + QLatin1Char('|') + QString::number(size);
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QRadialGradient gradient(QPointF(size * 0.3, size * 0.25), size * 0.9);
    gradient.setColorAt(0.0, color1.lighter(115));
    gradient.setColorAt(1.0, color2.darker(130));
    painter.setBrush(gradient);
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(QRectF(0, 0, size, size));

    const QString text = initials(name);
    QFont f = font(qMax(10, int(size * 0.34)), QFont::Black);
    painter.setFont(f);
    painter.setPen(QColor(255, 255, 255, 235));
    painter.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, text);

    if (cache.size() > 256)
        cache.clear();
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

}
