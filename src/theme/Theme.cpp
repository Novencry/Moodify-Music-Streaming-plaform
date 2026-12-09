#include "Theme.h"

#include "ArtworkCache.h"
#include "Track.h"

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
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QFontMetrics>
#include <QHash>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QRadialGradient>
#include <QSvgRenderer>
#include <QVector>
#include <QtMath>

#include <algorithm>


using namespace moodify;
namespace {

constexpr const char *kPopupRadiusProperty = "moodifyPopupRadius";
constexpr const char *kPopupRoundTopProperty = "moodifyPopupRoundTop";
constexpr const char *kClipRadiusProperty = "moodifyClipRadius";

// Menus and combo popups are opaque top-level windows whose QSS border-radius
// only rounds the painted frame, so their square window corners show. The
// style masks the window to the same radius, which the stylesheet reads from
// these constants.
constexpr int kMenuRadius = 16;
constexpr int kComboPopupRadius = 10;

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
        return widget->property(kClipRadiusProperty).toInt();
    }

    static int popupRadius(const QWidget *widget)
    {
        const int radius = widget->property(kPopupRadiusProperty).toInt();
        if (radius > 0)
            return radius;
        if (qobject_cast<const QMenu *>(widget))
            return kMenuRadius;
        if (widget->inherits("QComboBoxPrivateContainer"))
            return kComboPopupRadius;
        return 0;
    }

    static void applyMask(QWidget *widget)
    {
        const int radius = qMax(popupRadius(widget), clipRadius(widget));
        const QRectF rect(widget->rect());
        QPainterPath path;
        path.addRoundedRect(rect, radius, radius);
        const QVariant roundTop = widget->property(kPopupRoundTopProperty);
        if (roundTop.isValid() && !roundTop.toBool()) {
            QPainterPath top;
            top.addRect(QRectF(rect.left(), rect.top(), rect.width(), radius));
            path = path.united(top);
        }
        widget->setMask(QRegion(path.toFillPolygon().toPolygon()));
    }
};

const char *kStyleSheet = R"QSS(
QWidget {
    color: #F5F5F7;
    font-family: "Segoe UI", "Inter", "Helvetica Neue", Arial;
    font-size: 13px;
}
QMainWindow, QWidget#RootWindow, QWidget#TitleBar {
    background: transparent;
}
QFrame#Sidebar {
    background-color: rgba(26, 26, 36, 102);
    border-radius: 24px;
    border: 1px solid rgba(255, 255, 255, 96);
}
QFrame#RightPanel {
    background-color: rgba(26, 26, 36, 102);
    border-radius: 24px;
    border: 1px solid rgba(255, 255, 255, 64);
}
QFrame#ContentCard {
    background-color: rgba(22, 22, 30, 102);
}
QFrame#PlayerBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 rgba(255, 255, 255, 89), stop:0.45 rgba(255, 255, 255, 79), stop:1 rgba(255, 255, 255, 70));
    border: 1px solid rgba(255, 255, 255, 96);
    border-radius: 36px;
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
QLabel {
    background: transparent;
    color: #F5F5F7;
}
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
    border-radius: 15px;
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
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #363642, stop:1 #1E1E28);
    border: 1px solid rgba(255, 255, 255, 48);
    padding: 6px;
}
QMenu::item {
    padding: 8px 32px 8px 12px;
    border-radius: 10px;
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
        add(QStringLiteral("radar"),
            QStringLiteral("<g transform='translate(4 4) scale(1.5)'><path fill='%1' d='M6.634 1.135A7 7 0 0 1 15 8a.5.5 0 0 1-1 0 6 6 0 1 0-6.5 5.98v-1.005A5 5 0 1 1 13 8a.5.5 0 0 1-1 0 4 4 0 1 0-4.5 3.969v-1.011A2.999 2.999 0 1 1 11 8a.5.5 0 0 1-1 0 2 2 0 1 0-2.5 1.936v-1.07a1 1 0 1 1 1 0V15.5a.5.5 0 0 1-1 0v-.518a7 7 0 0 1-.866-13.847'/></g>"));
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
        add(QStringLiteral("pip"),
            QStringLiteral("<rect x='3' y='5' width='18' height='14' rx='2.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path fill='%1' d='M14 12.5h5v5h-5z'/>"));
        add(QStringLiteral("globe"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M3.6 12h16.8M12 3.5c2.4 2.3 3.6 5.2 3.6 8.5s-1.2 6.2-3.6 8.5c-2.4-2.3-3.6-5.2-3.6-8.5s1.2-6.2 3.6-8.5z' "
                           "fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("restore"),
            QStringLiteral("<rect x='5' y='8' width='11' height='11' fill='none' stroke='%1' stroke-width='1.6'/>"
                           "<path d='M8 8V5h11v11h-3' fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("close"),
            QStringLiteral("<path d='M6 6l12 12M18 6 6 18' stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("pin"),
            QStringLiteral("<path d='M9 3h6l-1 6 4 4v2h-5v6h-2v-6H6v-2l4-4z' fill='%1'/>"));
        add(QStringLiteral("edit"),
            QStringLiteral("<path d='M12 20h9' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round'/>"
                           "<path d='M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1 1-4z' fill='none' "
                           "stroke='%1' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("clock"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M12 7v5.5l3.5 2' fill='none' stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("music"),
            QStringLiteral("<path fill='%1' d='M9 18.5a2.8 2.8 0 1 1-1.6-2.5V5.5L20 3v13.2a2.8 2.8 0 1 1-1.6-2.5V6.4L9 8.2z'/>"));
        add(QStringLiteral("moon"),
            QStringLiteral("<path fill='%1' d='M20.4 13.6A8.1 8.1 0 1 1 10.4 3.6a6.6 6.6 0 0 0 10 10z'/>"));
        add(QStringLiteral("sun"),
            QStringLiteral("<circle cx='12' cy='12' r='4' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path d='M12 2.5v2.2M12 19.3v2.2M2.5 12h2.2M19.3 12h2.2M5 5l1.6 1.6M17.4 17.4 19 19M19 5l-1.6 1.6M6.6 17.4 5 19' "
                           "stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"));
        add(QStringLiteral("contrast"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path fill='%1' d='M12 3.5a8.5 8.5 0 0 1 0 17z'/>"));
        add(QStringLiteral("sliders"),
            QStringLiteral("<path d='M4 21v-7M4 10V3M12 21v-9M12 8V3M20 21v-5M20 12V3M1 14h6M9 8h6M17 16h6' "
                           "fill='none' stroke='%1' stroke-width='2' stroke-linecap='round'/>"));
        add(QStringLiteral("power"),
            QStringLiteral("<path d='M12 3v8' fill='none' stroke='%1' stroke-width='2' "
                           "stroke-linecap='round'/>"
                           "<path d='M6.2 6.6a8 8 0 1 0 11.6 0' fill='none' stroke='%1' "
                           "stroke-width='2' stroke-linecap='round'/>"));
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
        add(QStringLiteral("settings"),
            QStringLiteral("<circle cx='12' cy='12' r='3' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 0 1 0 2.83 2 2 0 0 1-2.83 0l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 0 1-2.83 0 2 2 0 0 1 0-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1-2-2 2 2 0 0 1 2-2h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 0 1 0-2.83 2 2 0 0 1 2.83 0l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 0 1 2.83 0 2 2 0 0 1 0 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 0 1 2 2 2 2 0 0 1-2 2h-.09a1.65 1.65 0 0 0-1.51 1z' fill='none' stroke='%1' stroke-width='1.7' stroke-linejoin='round'/>"));
        add(QStringLiteral("trending"),
            QStringLiteral("<path d='M23 6l-9.5 9.5-5-5L1 18' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"
                           "<path d='M17 6h6v6' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("contact"),
            QStringLiteral("<rect x='2.5' y='5' width='19' height='14' rx='2.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<circle cx='8.3' cy='10.8' r='2' fill='none' stroke='%1' stroke-width='1.6'/>"
                           "<path d='M5.4 16.2c.9-1.7 4.9-1.7 5.8 0M14.3 9.6h4.9M14.3 13h4.9' fill='none' "
                           "stroke='%1' stroke-width='1.6' stroke-linecap='round'/>"));
        return map;
    }();
    return icons;
}

}

namespace Theme {

// iTunes/Apple-style default accent; replaced by the dynamic artwork
// accent in setAccent() as soon as a track plays.
static QColor s_accent = QColor(0xFA, 0x2D, 0x48);
static bool s_darkMode = false;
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

}

namespace Theme {

QColor green() { return s_accent; }
QColor accent() { return s_accent; }
QColor accentBright() { return s_accent.lighter(118); }
QColor background() { return QColor(0x12, 0x12, 0x1A); }
QColor surface() { return s_surface; }
QColor card() { return s_card; }
QColor hover() { return s_hover; }
QColor muted() { return s_muted; }
QColor text() { return s_text; }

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
    return onSandedGlass(widget) ? QColor(0x1D, 0x1D, 0x1F) : s_text;
}

QColor panelMuted(const QWidget *widget)
{
    return onSandedGlass(widget) ? QColor(0x55, 0x56, 0x5E) : s_muted;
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
    if (!accent.isValid())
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
        if (saved >= 0 && saved <= 2)
            s_themeMode = static_cast<ThemeMode>(saved);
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
    if (mode == ThemeMode::Dark)
        setDarkMode(true);
    else if (mode == ThemeMode::Light)
        setDarkMode(false);
}

ThemeMode cycleThemeMode()
{
    const ThemeMode next = themeMode() == ThemeMode::Dynamic ? ThemeMode::Dark
                             : themeMode() == ThemeMode::Dark   ? ThemeMode::Light
                                                                : ThemeMode::Dynamic;
    setThemeMode(next);
    return next;
}

void applyTrackTheme(const Track &track)
{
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
    if (themeMode() == ThemeMode::Dark)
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
    widget->setProperty(kClipRadiusProperty, radius);
}

void roundPopup(QWidget *popup, int radius, bool roundTop)
{
    popup->setProperty(kPopupRadiusProperty, radius);
    popup->setProperty(kPopupRoundTopProperty, roundTop);
}

QStyle *createStyle()
{
    return new MoodifyStyle(QStyleFactory::create(QStringLiteral("Fusion")));
}

QString styleSheet()
{
    QString qss = QString::fromLatin1(kStyleSheet);
    qss.replace(QLatin1String("#1DB954"), s_accent.name());
    qss.replace(QLatin1String("#1ED760"), accentBright().name());
    qss += QStringLiteral(
               "QMenu { border-radius: %1px; }"
               "QComboBoxPrivateContainer { border-radius: %2px; }"
               "QFrame#ModalCard { border-radius: %3px; }"
               "QFrame#ContentCard { border: %4px solid rgba(255, 255, 255, 84);"
               " border-radius: %5px; }"
               "QFrame#VideoFrame { background-color: #000000; border-radius: %6px; }")
               .arg(kMenuRadius).arg(kComboPopupRadius).arg(kModalCardRadius)
               .arg(kContentCardBorder).arg(kContentCardRadius).arg(kMediaRadius);

    // Liquid-glass panels: vertical gradient (lighter specular top edge
    // fading down) over the translucent accent-tinted base colors.
    const auto glassGradient = [](const QColor &base) {
        QColor top = base.lighter(124);
        top.setAlpha(qMin(255, base.alpha() + 28));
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
               .arg(s_darkMode ? glassGradient(s_surface) : sandedGradient(111, 99, 84),
                    glassGradient(s_surface),
                    s_darkMode ? glassGradient(s_content) : sandedGradient(90, 77, 63),
                    glassGradient(s_card), glassGradient(s_hover));

    // Dark text/controls scoped to the sanded-glass panels (they are light
    // slabs now). The right panel, menus and dialogs keep the dark-glass
    // values above. Counter-rules at the end restore white text where it
    // sits on artwork/dark capsules inside the light panels: playlist
    // headers (objectName PageHeader) and the player bar's inset
    // now-playing pill.
    // In dark mode this whole block is skipped: the base stylesheet's
    // dark-glass/light-text values apply to every panel instead.
    if (!s_darkMode) {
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

    if (s_darkMode) {
        // Player bar in dark glass (the base rule is the light sanded
        // gradient; labels/sliders already use light colors there).
        qss += QStringLiteral(
                   "QFrame#PlayerBar {"
                   " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                   " stop:0 rgba(46, 48, 60, 208), stop:0.5 rgba(32, 34, 44, 218),"
                   " stop:1 rgba(21, 21, 29, 228));"
                   " border: 1px solid rgba(255, 255, 255, 72); }"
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
        if (!s_darkMode) {
            searchQss = QStringLiteral(
                "QLineEdit#GlobalSearch {"
                " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                " stop:0 rgba(255, 255, 255, 216), stop:1 rgba(255, 255, 255, 205));"
                " border: 1px solid rgba(255, 255, 255, 96);"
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
            QColor seam = s_surface;
            seam.setAlpha(238);
            QColor top = s_surface;
            top.setAlpha(248);
            QColor focusSeam = s_surface;
            focusSeam.setAlpha(242);
            searchQss = QStringLiteral(
                            "QLineEdit#GlobalSearch {"
                            " background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                            " stop:0 %1, stop:1 %2);"
                            " border: 1px solid rgba(255, 255, 255, 72);"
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
        searchQss.replace(QLatin1String("#1DB954"), s_accent.name());
        qss += searchQss;
    }

    // Table header: static white-grey frosted band (not tinted by the
    // dynamic accent) — specular top edge, fading down into the card,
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
               " border: 1px solid rgba(255, 255, 255, 52);"
               " border-radius: 20px; }"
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
               " border-radius: 16px; padding: 7px 16px; color: #F5F5F7; }"
               "QFrame#EqCard QPushButton#OutlinePill:hover {"
               " border-color: #FFFFFF; background: rgba(255, 255, 255, 16); }"
               "QFrame#EqCard QToolButton#IconButton:hover {"
               " background-color: rgba(255, 255, 255, 24); }");
    // Qt drops a whole gradient whose stops are comma separated, with no warning.
    Q_ASSERT_X(!qss.contains(QRegularExpression(QStringLiteral("stop:\\s*[0-9.]+\\s*,"))),
               "Theme::styleSheet", "write gradient stops as \"stop:0 color\", without a comma");
    return qss;
}

QFont font(int pixelSize, QFont::Weight weight)
{
    // Cached: this is called 2-5x per paint in custom painters, and
    // constructing a QFont("Segoe UI") involves string allocation +
    // font-database matching every time.
    static QHash<quint64, QFont> cache;
    const quint64 cacheKey = (quint64(quint32(pixelSize)) << 16) | quint64(quint32(weight));
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    QFont f(QStringLiteral("Segoe UI"));
    f.setStyleHint(QFont::SansSerif);
    f.setPixelSize(pixelSize);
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
        // Cache the parsed renderer per (icon, ink): a pixmap-cache
        // miss used to re-parse the SVG document every time, and a
        // theme toggle re-renders every icon with the other ink in
        // the middle of one repaint pass.
        static QHash<QString, QSvgRenderer *> renderers;
        const QString rendererKey =
            name + QLatin1Char('|') + color.name(QColor::HexRgb);
        auto rit = renderers.constFind(rendererKey);
        if (rit == renderers.constEnd()) {
            while (renderers.size() > 1024) {
                auto oldest = renderers.begin();
                delete oldest.value();
                renderers.remove(oldest.key());
            }
            QString svg = it.value();
            svg.replace(QStringLiteral("%1"), color.name(QColor::HexRgb));
            rit = renderers.insert(rendererKey, new QSvgRenderer(svg.toUtf8()));
        }
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        rit.value()->render(&painter, QRectF(0, 0, size, size));
    }
    // Gradual trim, not clear-all: crossing 512 during a paint pass
    // (a theme toggle repaints everything at once) used to drop
    // every cached icon and re-render them all in that same frame.
    while (cache.size() > 512)
        cache.remove(cache.begin().key());
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

QIcon icon(const QString &name, const QColor &color, int size)
{
    return QIcon(iconPixmap(name, color, size));
}

QString initials(const QString &key)
{
    const QString text = key.section(kCoverKeyArtistSeparator, 0, 0);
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

    // Gradual trim (see iconPixmap): clear-all here regenerated
    // every placeholder gradient in the middle of a repaint burst.
    while (cache.size() > 256)
        cache.remove(cache.begin().key());
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

QPixmap coverFor(const Track &track, int size)
{
    return cover(ArtworkCache::keyFor(track),
                 track.color1.isValid() ? track.color1 : QColor(0x28, 0x28, 0x28),
                 track.color2.isValid() ? track.color2 : QColor(0x53, 0x53, 0x53), size);
}

QImage artworkBackdrop(const QPixmap &art, const QSize &targetSize)
{
    if (art.isNull() || targetSize.isEmpty())
        return QImage();

    // Multi-pass smoothing: repeated halving-ish downscales blur far
    // better than a single scaled() and stays cheap at backdrop sizes.
    QImage small = art.toImage().scaledToWidth(96, Qt::SmoothTransformation);
    small = small.scaledToWidth(32, Qt::SmoothTransformation);
    small = small.scaledToWidth(12, Qt::SmoothTransformation);
    QImage full = small.scaled(targetSize, Qt::KeepAspectRatioByExpanding,
                               Qt::SmoothTransformation);

    QPainter painter(&full);
    QLinearGradient shade(0, 0, 0, full.height());
    shade.setColorAt(0.0, QColor(0, 0, 0, 105));
    shade.setColorAt(0.55, QColor(0, 0, 0, 80));
    shade.setColorAt(1.0, QColor(0, 0, 0, 165));
    painter.fillRect(full.rect(), shade);
    QRadialGradient vignette(QPointF(full.width() / 2.0, full.height() / 2.0),
                             qMax(full.width(), full.height()) * 0.75);
    vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
    vignette.setColorAt(1.0, QColor(0, 0, 0, 140));
    painter.fillRect(full.rect(), vignette);
    painter.end();
    return full;
}

void paintBackdropBlobs(QPainter &painter, const QRectF &rect, const QColor &color1,
                        const QColor &color2, qreal t)
{
    const QColor c1 = color1.isValid() ? color1 : QColor(0x3c, 0x3a, 0x55);
    const QColor c2 = color2.isValid() ? color2 : QColor(0x28, 0x32, 0x46);
    const qreal w = rect.width();
    const qreal h = rect.height();
    if (w <= 0 || h <= 0)
        return;

    // Three palette glows drifting on slow, incommensurate sine paths
    // (ivLyrics colour-gradient background). Screen blending lifts the
    // artwork without washing the white lyric text out.
    struct Blob {
        QColor color;
        int alpha;
        QPointF center;
        qreal radius;
    };
    const qreal diag = qMax(w, h);
    const QVector<Blob> blobs = {
        {c2, 115,
         QPointF(rect.left() + w * (0.30 + 0.28 * qSin(t * 0.11)),
                 rect.top() + h * (0.32 + 0.22 * qCos(t * 0.09))),
         diag * 0.55},
        {c1, 105,
         QPointF(rect.left() + w * (0.72 + 0.24 * qSin(t * 0.07 + 2.1)),
                 rect.top() + h * (0.68 + 0.20 * qCos(t * 0.13 + 1.3))),
         diag * 0.48},
        {c1.lighter(140), 70,
         QPointF(rect.left() + w * (0.55 + 0.30 * qSin(t * 0.05 + 4.0)),
                 rect.top() + h * (0.18 + 0.20 * qCos(t * 0.08 + 0.7))),
         diag * 0.38},
    };

    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Screen);
    painter.setPen(Qt::NoPen);
    for (const Blob &blob : blobs) {
        QRadialGradient glow(blob.center, blob.radius);
        QColor solid = blob.color;
        solid.setAlpha(blob.alpha);
        QColor transparent = blob.color;
        transparent.setAlpha(0);
        glow.setColorAt(0.0, solid);
        glow.setColorAt(1.0, transparent);
        painter.setBrush(glow);
        painter.drawEllipse(QRectF(blob.center.x() - blob.radius,
                                   blob.center.y() - blob.radius, blob.radius * 2,
                                   blob.radius * 2));
    }
    painter.restore();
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

    while (cache.size() > 256)
        cache.remove(cache.begin().key());
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

}

#include "Theme.moc"
