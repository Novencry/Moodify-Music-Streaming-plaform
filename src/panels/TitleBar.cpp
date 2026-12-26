#include "TitleBar.h"

#include "AvatarWidget.h"
#include "FlatMenu.h"
#include "Theme.h"

#include <QAction>
#include <QDateTime>
#include <QEnterEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

namespace {

// Frosted-glass backdrop: downscale+upscale blur (two passes) plus a
// gentle desaturation of whatever is behind the popover, so the panel
// reads as real translucent frosted glass over the live UI. (Same
// technique as the sidebar's create popover and the search popup.)
QPixmap frostedGlassCapture(const QPixmap &src)
{
    if (src.isNull())
        return {};
    QImage small = src.toImage().scaled(qMax(1, src.width() / 8),
                                        qMax(1, src.height() / 8),
                                        Qt::IgnoreAspectRatio,
                                        Qt::SmoothTransformation);
    small = small.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < small.height(); ++y) {
        for (int x = 0; x < small.width(); ++x) {
            const QColor c = small.pixelColor(x, y);
            const int lum = (c.red() * 299 + c.green() * 587 + c.blue() * 114) / 1000;
            small.setPixelColor(x, y,
                                QColor(int(c.red() + (lum - c.red()) * 0.35),
                                       int(c.green() + (lum - c.green()) * 0.35),
                                       int(c.blue() + (lum - c.blue()) * 0.35)));
        }
    }
    const QImage tiny = small.scaled(qMax(1, small.width() / 2),
                                     qMax(1, small.height() / 2),
                                     Qt::IgnoreAspectRatio,
                                     Qt::SmoothTransformation);
    const QImage blurred = tiny.scaled(src.size(), Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
    return QPixmap::fromImage(blurred);
}

// Thin divider used between menu groups (same look as the sidebar
// create popover's CreateMenuDivider).
QFrame *makeMenuDivider(QWidget *parent)
{
    auto *divider = new QFrame(parent);
    divider->setObjectName(QStringLiteral("CreateMenuDivider"));
    divider->setStyleSheet(Theme::darkMode()
                               ? QStringLiteral("background: rgba(255, 255, 255, 28);")
                               : QStringLiteral("background: rgba(0, 0, 0, 26);"));
    divider->setFixedHeight(1);
    return divider;
}

QString relativeTime(qint64 secs)
{
    if (secs <= 0)
        return {};
    const qint64 diff = QDateTime::currentSecsSinceEpoch() - secs;
    if (diff < 60)
        return QStringLiteral("now");
    if (diff < 3600)
        return QStringLiteral("%1m").arg(diff / 60);
    if (diff < 86400)
        return QStringLiteral("%1h").arg(diff / 3600);
    if (diff < 7 * 86400)
        return QStringLiteral("%1d").arg(diff / 86400);
    return QDateTime::fromSecsSinceEpoch(secs).toString(QStringLiteral("MMM d"));
}

// One option row in a glass menu: frosted icon badge, bold title,
// muted subtitle, optional trailing text (relative time) and unread
// dot. Painted + hover/press handled here, mirroring the sidebar's
// CreateMenuRow so every popover in the app feels the same.
class MenuRow : public QWidget
{
public:
    MenuRow(const QString &iconName, const QColor &iconColor, const QString &title,
            const QString &subtitle, const QString &trailing, bool unread, QWidget *parent)
        : QWidget(parent)
        , m_title(title)
        , m_subtitle(subtitle)
        , m_trailing(trailing)
        , m_unread(unread)
    {
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
        setAccessibleName(title);
        const bool oneLine = subtitle.isEmpty() && trailing.isEmpty();
        if (Theme::minimal()) {
            setFixedHeight(FlatMenu::rowHeight(!oneLine));
            m_icon = FlatMenu::icon(iconName);
        } else {
            setFixedHeight(Theme::scaled(oneLine ? 42 : 54));
            m_icon = Theme::iconPixmap(iconName, iconColor, 17);
        }
    }

    std::function<void()> onActivated;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (Theme::minimal()) {
            FlatMenu::paintRow(painter, rect(),
                               {m_icon, m_title, m_subtitle, m_trailing, m_unread, m_hover});
            return;
        }

        const bool dark = Theme::darkMode();
        if (m_pressed || m_hover) {
            QPainterPath path;
            path.addRoundedRect(QRectF(rect()).adjusted(6, 2, -6, -2), 12, 12);
            painter.fillPath(path,
                             m_pressed ? (dark ? QColor(255, 255, 255, 32)
                                               : QColor(0, 0, 0, 24))
                                       : (dark ? QColor(255, 255, 255, 18)
                                               : QColor(0, 0, 0, 14)));
        }

        const QRect badgeRect(12, height() / 2 - 15, 30, 30);
        painter.setPen(dark ? QColor(255, 255, 255, 40) : QColor(0, 0, 0, 18));
        painter.setBrush(dark ? QColor(255, 255, 255, 28) : QColor(255, 255, 255, 150));
        painter.drawEllipse(badgeRect);
        painter.drawPixmap(badgeRect.center() - QPoint(m_icon.width() / 2, m_icon.height() / 2),
                           m_icon);

        const int textX = badgeRect.right() + 10;
        const int trailingReserve = m_trailing.isEmpty() ? 12 : 66;
        const int textW = qMax(10, width() - textX - trailingReserve);
        const int titleY = m_subtitle.isEmpty() && m_trailing.isEmpty() ? height() / 2 - Theme::scaled(9)
                                                                        : height() / 2 - Theme::scaled(15);

        const QFont titleFont = Theme::font(13, QFont::DemiBold);
        painter.setFont(titleFont);
        painter.setPen(dark ? Theme::text() : QColor(0x1D, 0x1D, 0x1F));
        painter.drawText(QRect(textX, titleY, textW, Theme::scaled(18)), Qt::AlignLeft | Qt::AlignVCenter,
                         QFontMetrics(titleFont).elidedText(m_title, Qt::ElideRight, textW));

        if (!m_subtitle.isEmpty()) {
            painter.setFont(Theme::font(12));
            painter.setPen(dark ? Theme::muted() : QColor(0x55, 0x56, 0x5E));
            painter.drawText(QRect(textX, height() / 2 + Theme::scaled(3), textW, Theme::scaled(16)),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             painter.fontMetrics().elidedText(m_subtitle, Qt::ElideRight,
                                                             textW));
        }

        if (!m_trailing.isEmpty()) {
            painter.setFont(Theme::font(11));
            painter.setPen(dark ? Theme::muted() : QColor(0x55, 0x56, 0x5E));
            painter.drawText(QRect(width() - 12 - Theme::scaled(54), titleY + 1, Theme::scaled(54), Theme::scaled(16)),
                             Qt::AlignRight | Qt::AlignVCenter, m_trailing);
        }

        if (m_unread) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(QStringLiteral("#1DB954")));
            painter.drawEllipse(QPoint(width() - 18, titleY + 26), 4, 4);
        }
    }

    void enterEvent(QEnterEvent *event) override
    {
        m_hover = true;
        update();
        QWidget::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hover = false;
        m_pressed = false;
        update();
        QWidget::leaveEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_pressed = true;
            update();
        }
        QWidget::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_pressed = false;
            update();
            // The callback closes (and destroys) the popup, so
            // nothing may touch this row after it returns: copy the
            // callback, invoke it, and bail out without calling the
            // base handler on a potentially destroyed `this`.
            const std::function<void()> callback = onActivated;
            if (callback) {
                callback();
                return;
            }
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    QPixmap m_icon;
    QString m_title;
    QString m_subtitle;
    QString m_trailing;
    bool m_unread = false;
    bool m_hover = false;
    bool m_pressed = false;
};

// Frosted-glass menu popover: the same surface the sidebar's create
// popover and the search-history popup paint (blurred backdrop capture
// under a theme-aware glass gradient, 16px rounded corners), with a
// fade + settle entrance. Qt::Popup dismisses on outside click/Esc
// like a system menu.
constexpr int kGlassMenuRadius = 16;

class GlassMenuPopup : public QWidget
{
public:
    explicit GlassMenuPopup(QWidget *parent = nullptr) : QWidget(parent)
    {
        setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
        Theme::roundPopup(this, kGlassMenuRadius);
        setAttribute(Qt::WA_DeleteOnClose);

        m_layout = new QVBoxLayout(this);
        const int margin = Theme::minimal() ? FlatMenu::kMargin : 8;
        m_layout->setContentsMargins(margin, margin, margin, margin);
        m_layout->setSpacing(Theme::minimal() ? 0 : 2);
    }

    QVBoxLayout *layout() const { return m_layout; }

    void addDivider() { m_layout->addWidget(makeMenuDivider(this)); }

    void setFrostedBackdrop(const QPixmap &pixmap) { m_backdrop = pixmap; }

    // Open animation: fade + slide in from the anchor edge, through
    // windowOpacity.
    void animateOpen(const QPoint &finalPos, bool upward)
    {
        for (QParallelAnimationGroup *group : findChildren<QParallelAnimationGroup *>())
            group->stop();
        setWindowOpacity(0.0);
        const QPoint startPos = finalPos + QPoint(0, upward ? 10 : -10);
        move(startPos);
        auto *fade = new QPropertyAnimation(this, "windowOpacity", this);
        fade->setDuration(220);
        fade->setStartValue(0.0);
        fade->setEndValue(1.0);
        fade->setEasingCurve(Theme::easeOutQuint());
        auto *slide = new QPropertyAnimation(this, "pos", this);
        slide->setDuration(220);
        slide->setStartValue(startPos);
        slide->setEndValue(finalPos);
        slide->setEasingCurve(Theme::easeOutQuint());
        auto *group = new QParallelAnimationGroup(this);
        group->addAnimation(fade);
        group->addAnimation(slide);
        connect(group, &QParallelAnimationGroup::finished, this,
                [this] { setWindowOpacity(1.0); });
        group->start(QAbstractAnimation::DeleteWhenStopped);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!isVisible())
            return;
        QPainter painter(this);
        if (!painter.isActive())
            return;
        if (Theme::minimal()) {
            FlatMenu::paintSurface(painter, rect());
            return;
        }
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), Theme::corner(kGlassMenuRadius),
                            Theme::corner(kGlassMenuRadius));
        // Opaque window: Theme::roundPopup masks the corners, so the whole
        // rect is painted, starting from the blurred capture or a solid base.
        const bool hasBackdrop = !m_backdrop.isNull();
        if (hasBackdrop) {
            painter.drawPixmap(QRectF(rect()), m_backdrop,
                               QRectF(0, 0, m_backdrop.width(), m_backdrop.height()));
        } else {
            painter.fillRect(rect(), Theme::darkMode() ? Theme::card().darker(112)
                                                       : QColor(246, 246, 248));
        }
        // Surface follows the app theme (same gradient stops as the
        // sidebar create popover): sanded white glass in light mode,
        // accent-tinted dark glass in dark mode.
        QLinearGradient glass(QPointF(0, 0), QPointF(0, height()));
        if (Theme::darkMode()) {
            QColor top = Theme::card().lighter(118);
            top.setAlpha(hasBackdrop ? 208 : 238);
            QColor mid = Theme::card();
            mid.setAlpha(hasBackdrop ? 196 : 226);
            QColor bottom = Theme::card().darker(112);
            bottom.setAlpha(hasBackdrop ? 184 : 214);
            glass.setColorAt(0.0, top);
            glass.setColorAt(0.45, mid);
            glass.setColorAt(1.0, bottom);
            painter.fillPath(path, glass);
            painter.setPen(QColor(255, 255, 255, 46));
            painter.drawPath(path);
            painter.setPen(QColor(255, 255, 255, 70));
        } else {
            glass.setColorAt(0.0, QColor(255, 255, 255, hasBackdrop ? 125 : 232));
            glass.setColorAt(0.45, QColor(255, 255, 255, hasBackdrop ? 110 : 218));
            glass.setColorAt(1.0, QColor(255, 255, 255, hasBackdrop ? 95 : 204));
            painter.fillPath(path, glass);
            painter.setPen(QColor(0, 0, 0, 38));
            painter.drawPath(path);
            painter.setPen(QColor(255, 255, 255, 120));
        }
        painter.drawLine(22, 1, width() - 22, 1);
    }

private:
    QVBoxLayout *m_layout = nullptr;
    QPixmap m_backdrop;
};

QString iconForCategory(moodify::NotificationCategory category)
{
    switch (category) {
    case moodify::NotificationCategory::NewRelease:
        return QStringLiteral("music");
    case moodify::NotificationCategory::TopChart:
        return QStringLiteral("trending");
    case moodify::NotificationCategory::AppUpdate:
        return QStringLiteral("download");
    }
    return QStringLiteral("bell");
}

} // namespace

TitleBar::TitleBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("TitleBar"));
    setFixedHeight(60);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(12, 8, 12, 8);
    layout->setSpacing(4);

    m_back = makeButton(QStringLiteral("chevron-left"), QStringLiteral("Go back"));
    m_forward = makeButton(QStringLiteral("chevron-right"), QStringLiteral("Go forward"));
    m_home = makeButton(QStringLiteral("home"), QStringLiteral("Home"));
    m_home->setProperty("homeButton", true);
    layout->addWidget(m_back);
    layout->addWidget(m_forward);
    layout->addWidget(m_home);
    layout->addSpacing(8);
    layout->addStretch(1);

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("GlobalSearch"));
    m_search->setPlaceholderText(tr("What do you want to play?"));
    m_search->setAccessibleName(QStringLiteral("Search"));
    m_search->setAccessibleDescription(QStringLiteral("Search songs, artists, albums and podcasts"));
    m_search->setClearButtonEnabled(true);
    m_search->setFixedHeight(40);
    m_search->setMinimumWidth(220);
    m_search->setMaximumWidth(460);
    // The search bar is a frosted pill whose ink flips with the panel
    // mode (dark on the light sanded glass, light on dark glass), so
    // the leading icon follows instead of staying light-on-light.
    m_searchAction = m_search->addAction(
        Theme::icon(QStringLiteral("search"),
                    Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E), 16),
        QLineEdit::LeadingPosition);
    layout->addWidget(m_search, 2);
    layout->addStretch(1);

    m_themeButton = makeButton(QStringLiteral("contrast"), QStringLiteral("Theme: Dynamic"));
    connect(m_themeButton, &QToolButton::clicked, this, [this] {
        Theme::cycleThemeMode();
        refreshThemeButton();
        emit themeModeChanged();
    });
    refreshThemeButton();

    m_bell = makeButton(QStringLiteral("bell"), QStringLiteral("Notifications"));
    connect(m_bell, &QToolButton::clicked, this, [this] { buildNotificationsMenu(); });
    // Unread-count badge pill overlapping the bell's top-right corner;
    // populated by setNotifications() (hidden while nothing is unread).
    m_notifBadge = new QLabel(m_bell);
    m_notifBadge->setAlignment(Qt::AlignCenter);
    m_notifBadge->setObjectName(QStringLiteral("NotificationBadge"));
    m_notifBadge->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_notifBadge->hide();

    m_profile = makeButton(QStringLiteral("user"), QStringLiteral("You"));
    QToolButton *profile = m_profile;
    connect(profile, &QToolButton::clicked, this, [this] { buildProfileMenu(); });

    layout->addWidget(m_themeButton);
    layout->addWidget(m_bell);
    layout->addWidget(profile);
    layout->addSpacing(8);

    QToolButton *minimize = makeButton(QStringLiteral("minimize"), QStringLiteral("Minimize"), 14);
    m_maximize = makeButton(QStringLiteral("maximize"), QStringLiteral("Maximize"), 14);
    QToolButton *close = makeButton(QStringLiteral("close"), QStringLiteral("Close"), 14);
    layout->addWidget(minimize);
    layout->addWidget(m_maximize);
    layout->addWidget(close);

    connect(m_back, &QToolButton::clicked, this, &TitleBar::backClicked);
    connect(m_forward, &QToolButton::clicked, this, &TitleBar::forwardClicked);
    connect(m_home, &QToolButton::clicked, this, &TitleBar::homeClicked);
    connect(m_search, &QLineEdit::textChanged, this, &TitleBar::searchChanged);
    connect(minimize, &QToolButton::clicked, this, [this] { window()->showMinimized(); });
    connect(m_maximize, &QToolButton::clicked, this, [this] {
        window()->isMaximized() ? window()->showNormal() : window()->showMaximized();
        updateMaximizeIcon();
    });
    connect(close, &QToolButton::clicked, this, [this] { window()->close(); });

    setBackEnabled(false);
    setForwardEnabled(false);
    placeHomeButton();
}

void TitleBar::setProfileName(const QString &name)
{
    m_profileName = name.trimmed();
    if (m_profile) {
        m_profile->setToolTip(m_profileName.isEmpty() ? QStringLiteral("You")
                                                      : m_profileName);
    }
}

void TitleBar::setCompact(bool compact)
{
    m_compact = compact;
    refreshThemeButton();
    m_search->setMinimumWidth(compact ? 120 : 220);
}

void TitleBar::setNotificationsEnabled(bool enabled)
{
    if (m_bell)
        m_bell->setVisible(enabled);
}

void TitleBar::setNotifications(const QList<moodify::NotificationItem> &items)
{
    const int previousUnread = m_unreadCount;
    m_notifications = items;
    m_unreadCount = 0;
    for (const moodify::NotificationItem &item : m_notifications) {
        if (!item.read)
            ++m_unreadCount;
    }
    updateNotificationBadge(m_unreadCount > previousUnread);
}

void TitleBar::updateNotificationBadge(bool animatePop)
{
    if (!m_notifBadge || !m_bell)
        return;
    if (m_unreadCount <= 0) {
        m_notifBadge->hide();
        return;
    }
    m_notifBadge->setText(m_unreadCount > 9 ? QStringLiteral("9+")
                                           : QString::number(m_unreadCount));
    const QFontMetrics metrics(m_notifBadge->font());
    const int badgeW = metrics.horizontalAdvance(m_notifBadge->text()) + 12;
    const int badgeH = 16;
    const QRect endRect(m_bell->width() - badgeW - 1, 1, badgeW, badgeH);
    m_notifBadge->show();
    m_notifBadge->raise();
    if (!animatePop) {
        m_notifBadge->setGeometry(endRect);
        return;
    }
    // Pop: overshoot from a slightly larger rect and settle with the
    // shared snap curve (see Theme::easeSnap).
    const QRect startRect(endRect.center().x() - (badgeW + 6) / 2,
                          endRect.center().y() - (badgeH + 6) / 2, badgeW + 6, badgeH + 6);
    m_notifBadge->setGeometry(startRect);
    auto *pop = new QPropertyAnimation(m_notifBadge, "geometry", m_notifBadge);
    pop->setDuration(240);
    pop->setStartValue(startRect);
    pop->setEndValue(endRect);
    pop->setEasingCurve(Theme::easeSnap());
    pop->start(QAbstractAnimation::DeleteWhenStopped);
}

void TitleBar::showGlassPopup(QToolButton *anchor, QWidget *popup)
{
    if (!anchor || !popup)
        return;
    if (m_openPopup == popup)
        return;
    if (m_openPopup) {
        m_openPopup->close();
        return;
    }

    m_openPopup = popup;
    m_popupAnchor = anchor;
    anchor->setCheckable(true);
    anchor->setChecked(true);
    connect(popup, &QObject::destroyed, this, [this, anchor] {
        m_popupClosedMs = QDateTime::currentMSecsSinceEpoch();
        if (anchor)
            anchor->setChecked(false);
    });

    // Right-align under the anchor (both popovers sit at the window's
    // top-right), clamped inside the window frame; flip above the
    // anchor if it would overflow the bottom.
    QPoint pos = anchor->mapToGlobal(
        QPoint(anchor->width() - popup->width(), anchor->height() + 8));
    const QRect bounds = window()->frameGeometry().adjusted(8, 8, -8, -8);
    pos.setX(qBound(bounds.left(), pos.x(), bounds.right() - popup->width()));
    bool opensUpward = false;
    if (pos.y() + popup->height() > bounds.bottom()) {
        pos.setY(qMax(bounds.top(),
                      anchor->mapToGlobal(QPoint(0, 0)).y() - popup->height() - 8));
        opensUpward = pos.y() < anchor->mapToGlobal(QPoint(0, 0)).y();
    }

    // Capture what's behind the popover (before it shows) and blur it
    // for the frosted-glass backdrop.
    auto *glass = static_cast<GlassMenuPopup *>(popup);
    if (QScreen *screen = Theme::minimal() ? nullptr : QGuiApplication::screenAt(pos)) {
        const qreal dpr = screen->devicePixelRatio();
        const QPixmap shot = screen->grabWindow(
            0, int(pos.x() * dpr), int(pos.y() * dpr),
            int(popup->width() * dpr), int(popup->height() * dpr));
        if (!shot.isNull())
            glass->setFrostedBackdrop(frostedGlassCapture(shot));
    }
    popup->move(pos);
    glass->animateOpen(pos, opensUpward);
    popup->show();
    popup->raise();
}

void TitleBar::buildProfileMenu()
{
    QToolButton *profile = m_profile;
    if (!profile)
        return;

    // Dropdown toggle: clicking the anchor while its popover is open
    // closes it (the press also closes a Qt::Popup first and then
    // delivers clicked, which would reopen it; suppress that within
    // 300 ms of a close from the same anchor). Same guard as the
    // sidebar's create popover.
    if (m_openPopup) {
        m_openPopup->close();
        return;
    }
    if (profile == m_popupAnchor
        && QDateTime::currentMSecsSinceEpoch() - m_popupClosedMs < 300)
        return;

    auto *popup = new GlassMenuPopup;
    const bool flat = Theme::minimal();
    const int width = flat ? 200 : 248;
    popup->setFixedWidth(width);
    QVBoxLayout *layout = popup->layout();

    // Header: avatar + account name (the identity ProfilePage and the
    // profile tooltip already use).
    auto *header = new QWidget(popup);
    header->setFixedHeight(42);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(8, 4, 8, 4);
    headerLayout->setSpacing(10);
    auto *avatar = new AvatarWidget(header);
    avatar->setFixedSize(30, 30);
    const QString profileName = m_profileName.isEmpty() ? QStringLiteral("You") : m_profileName;
    const uint nameHash = uint(qHash(profileName));
    avatar->setIdentity(profileName,
                        QColor::fromHsv(int(nameHash % 360), 165, 195),
                        QColor::fromHsv(int((nameHash >> 8) % 360), 165, 150));
    auto *name = new QLabel(profileName, header);
    name->setFont(Theme::font(14, QFont::DemiBold));
    name->setStyleSheet(QStringLiteral("color:%1;").arg(
        (Theme::darkMode() ? Theme::text() : QColor(0x1D, 0x1D, 0x1F)).name()));
    if (flat) {
        avatar->hide();
        headerLayout->setContentsMargins(12, 4, 12, 4);
        name->setFont(Theme::font(13, QFont::DemiBold));
        name->setText(QFontMetrics(name->font())
                          .elidedText(profileName, Qt::ElideRight, Theme::scaled(width) - 40));
    } else {
        headerLayout->addWidget(avatar);
    }
    headerLayout->addWidget(name);
    headerLayout->addStretch(1);
    layout->addWidget(header);
    popup->addDivider();

    const auto closeThen = [this, popup](std::function<void()> action) {
        return std::function<void()>([this, popup, action] {
            popup->close();
            // Run after the popover (WA_DeleteOnClose) is destroyed.
            QTimer::singleShot(0, this, [action] {
                if (action)
                    action();
            });
        });
    };
    const auto addRow = [this, popup, layout, flat, &closeThen](const QString &icon,
                                                          const QColor &iconColor,
                                                          const QString &entry) {
        auto *row = new MenuRow(flat ? QString() : icon, iconColor, entry, QString(), QString(),
                                false, popup);
        row->onActivated = closeThen([this, entry] { emit profileActionRequested(entry); });
        layout->addWidget(row);
    };

    addRow(QStringLiteral("user"), Theme::muted(), QStringLiteral("Account"));
    addRow(QStringLiteral("contact"), Theme::muted(), QStringLiteral("Profile"));
    addRow(QStringLiteral("settings"), Theme::muted(), QStringLiteral("Settings"));
    popup->addDivider();
    addRow(QStringLiteral("power"), Theme::accent(), QStringLiteral("Log out"));

    popup->resize(width, 480);
    popup->layout()->activate();
    const int popupHeight = popup->layout()->sizeHint().height();
    popup->setFixedSize(Theme::scaled(width), popupHeight);

    showGlassPopup(profile, popup);
}

void TitleBar::buildNotificationsMenu()
{
    if (!m_bell)
        return;
    if (m_openPopup) {
        m_openPopup->close();
        return;
    }
    if (m_bell == m_popupAnchor
        && QDateTime::currentMSecsSinceEpoch() - m_popupClosedMs < 300)
        return;

    emit notificationsOpened();

    auto *popup = new GlassMenuPopup;
    popup->setFixedWidth(368);
    QVBoxLayout *layout = popup->layout();

    // Header: title, unread pill and a close button (same header
    // pattern as the sidebar's create popover).
    auto *header = new QWidget(popup);
    header->setFixedHeight(36);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(Theme::minimal() ? 12 : 8, 2, 2, 2);
    headerLayout->setSpacing(8);
    auto *title = new QLabel(QStringLiteral("Notifications"), header);
    title->setFont(Theme::font(15, QFont::DemiBold));
    title->setStyleSheet(QStringLiteral("color:%1;").arg(
        (Theme::darkMode() ? Theme::text() : QColor(0x1D, 0x1D, 0x1F)).name()));
    headerLayout->addWidget(title);
    if (m_unreadCount > 0 && !Theme::minimal()) {
        auto *pill = new QLabel(QString::number(m_unreadCount), header);
        pill->setObjectName(QStringLiteral("Badge"));
        headerLayout->addWidget(pill);
    }
    headerLayout->addStretch(1);
    auto *closeBtn = new QToolButton(header);
    closeBtn->setObjectName(QStringLiteral("IconButton"));
    closeBtn->setIcon(Theme::icon(
        QStringLiteral("close"),
        Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E), 14));
    closeBtn->setFixedSize(28, 28);
    closeBtn->setCursor(Qt::PointingHandCursor);
    connect(closeBtn, &QToolButton::clicked, popup, [popup] { popup->close(); });
    closeBtn->setHidden(Theme::minimal());
    headerLayout->addWidget(closeBtn);
    layout->addWidget(header);
    popup->addDivider();

    const auto closeThen = [this, popup](std::function<void()> action) {
        return std::function<void()>([this, popup, action] {
            popup->close();
            QTimer::singleShot(0, this, [action] {
                if (action)
                    action();
            });
        });
    };

    if (m_notifications.isEmpty()) {
        // Empty state: everything the bell will ever show (new
        // releases, chart hits, app updates) described honestly.
        auto *empty = new QWidget(popup);
        empty->setFixedHeight(128);
        auto *emptyLayout = new QVBoxLayout(empty);
        emptyLayout->setContentsMargins(16, 8, 16, 8);
        emptyLayout->setSpacing(4);
        auto *emptyIcon = new QLabel(empty);
        emptyIcon->setAlignment(Qt::AlignCenter);
        emptyIcon->setPixmap(Theme::iconPixmap(
            QStringLiteral("bell"),
            Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E), 28));
        auto *emptyTitle = new QLabel(QStringLiteral("You're all caught up"), empty);
        emptyTitle->setAlignment(Qt::AlignCenter);
        emptyTitle->setFont(Theme::font(14, QFont::DemiBold));
        emptyTitle->setStyleSheet(QStringLiteral("color:%1;").arg(
            (Theme::darkMode() ? Theme::text() : QColor(0x1D, 0x1D, 0x1F)).name()));
        auto *emptySub = new QLabel(
            QStringLiteral("New releases, chart hits and app updates will show up here."),
            empty);
        emptySub->setAlignment(Qt::AlignCenter);
        emptySub->setWordWrap(true);
        emptySub->setFont(Theme::font(12));
        emptySub->setStyleSheet(QStringLiteral("color:%1;").arg(
            (Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E)).name()));
        emptyLayout->addWidget(emptyIcon);
        emptyLayout->addWidget(emptyTitle);
        emptyLayout->addWidget(emptySub);
        layout->addWidget(empty);
    } else {
        // Grouped list: one section per notification kind, with a
        // divider between groups, inside a scroll area.
        auto *content = new QWidget;
        auto *contentLayout = new QVBoxLayout(content);
        if (Theme::minimal()) {
            contentLayout->setContentsMargins(0, 0, 0, 0);
            contentLayout->setSpacing(0);
        } else {
            contentLayout->setContentsMargins(4, 4, 4, 4);
            contentLayout->setSpacing(2);
        }

        const moodify::NotificationCategory order[] = {
            moodify::NotificationCategory::NewRelease,
            moodify::NotificationCategory::TopChart,
            moodify::NotificationCategory::AppUpdate,
        };
        bool firstGroup = true;
        for (moodify::NotificationCategory category : order) {
            QList<moodify::NotificationItem> group;
            for (const moodify::NotificationItem &item : m_notifications) {
                if (item.category == category)
                    group.append(item);
            }
            if (group.isEmpty())
                continue;
            if (!firstGroup && !Theme::minimal())
                contentLayout->addWidget(makeMenuDivider(content));
            firstGroup = false;

            auto *groupHeader = new QWidget(content);
            groupHeader->setFixedHeight(26);
            auto *groupLayout = new QHBoxLayout(groupHeader);
            groupLayout->setContentsMargins(12, 0, 12, 0);
            auto *groupLabel = new QLabel(
                moodify::NotificationService::categoryTitle(category), groupHeader);
            groupLabel->setFont(Theme::font(11, QFont::Bold));
            groupLabel->setStyleSheet(QStringLiteral("color:%1;").arg(
                (Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E)).name()));
            groupLayout->addWidget(groupLabel);
            groupLayout->addStretch(1);
            contentLayout->addWidget(groupHeader);

            for (const moodify::NotificationItem &item : group) {
                auto *row = new MenuRow(iconForCategory(item.category), Theme::accent(),
                                        item.title, item.subtitle, relativeTime(item.createdSecs),
                                        !item.read, content);
                row->onActivated = closeThen(
                    [this, item] { emit notificationActivated(item); });
                contentLayout->addWidget(row);
            }
        }

        auto *scroll = new QScrollArea(popup);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setWidgetResizable(true);
        scroll->setWidget(content);
        const int contentHeight = contentLayout->sizeHint().height();
        scroll->setFixedHeight(qMin(contentHeight, 340));
        layout->addWidget(scroll);
    }

    if (m_unreadCount > 0) {
        popup->addDivider();
        auto *row = new MenuRow(Theme::minimal() ? QString() : QStringLiteral("check"),
                                Theme::muted(),
                                QStringLiteral("Mark all as read"), QString(), QString(),
                                false, popup);
        row->onActivated = closeThen([this] { emit markAllNotificationsRead(); });
        layout->addWidget(row);
    }

    popup->resize(368, 600);
    popup->layout()->activate();
    const int popupHeight = popup->layout()->sizeHint().height();
    popup->setFixedSize(Theme::scaled(368), popupHeight);

    showGlassPopup(m_bell, popup);
}

QToolButton *TitleBar::makeButton(const QString &iconName, const QString &tooltip, int size)
{
    auto *button = new QToolButton(this);
    button->setObjectName(QStringLiteral("IconButton"));
    button->setIcon(Theme::icon(iconName, Theme::text(), size));
    button->setIconSize(QSize(size, size));
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedSize(32, 32);
    button->setAutoRaise(true);
    return button;
}

void TitleBar::setBackEnabled(bool enabled)
{
    m_back->setEnabled(enabled);
}

void TitleBar::setForwardEnabled(bool enabled)
{
    m_forward->setEnabled(enabled);
}

void TitleBar::refreshThemeButton()
{
    if (!m_themeButton)
        return;
    // The Minimal theme replaces the modes this button cycles through.
    m_themeButton->setVisible(!m_compact && !Theme::minimal());
    const Theme::ThemeMode mode = Theme::themeMode();
    const char *icon = mode == Theme::ThemeMode::Dark   ? "moon"
                       : mode == Theme::ThemeMode::Light ? "sun"
                                                          : "contrast";
    m_themeButton->setIcon(Theme::icon(QLatin1String(icon), Theme::text(), 16));
    m_themeButton->setToolTip(mode == Theme::ThemeMode::Dark    ? tr("Theme: Dark. Click for Light")
                              : mode == Theme::ThemeMode::Light ? tr("Theme: Light. Click for High contrast")
                              : mode == Theme::ThemeMode::HighContrast
                                  ? tr("Theme: High contrast. Click for Dynamic")
                                  : tr("Theme: Dynamic (follows artwork). Click for Dark"));
}


void TitleBar::updateMaximizeIcon()
{
    if (!m_maximize)
        return;
    const bool maximized = window()->isMaximized();
    m_maximize->setIcon(Theme::icon(maximized ? QStringLiteral("restore")
                                              : QStringLiteral("maximize"),
                                   Theme::text(), 14));
}

void TitleBar::placeHomeButton()
{
    // Minimal keeps Home as a round button right beside the search.
    const bool minimal = Theme::minimal();
    const int size = minimal ? 40 : 32;
    if (m_home->width() == size)
        return;
    auto *row = static_cast<QHBoxLayout *>(layout());
    row->removeWidget(m_home);
    row->insertWidget(row->indexOf(minimal ? static_cast<QWidget *>(m_search) : m_forward) + (minimal ? 0 : 1),
                      m_home);
    m_home->setFixedSize(size, size);
    m_home->setIconSize(minimal ? QSize(20, 20) : QSize(16, 16));
    m_home->setIcon(Theme::icon(QStringLiteral("home"), Theme::text(), minimal ? 20 : 16));
}

bool TitleBar::event(QEvent *event)
{
    if (event->type() == QEvent::StyleChange && m_searchAction) {
        m_searchAction->setIcon(Theme::icon(
            QStringLiteral("search"),
            Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E), 16));
        refreshThemeButton();
        placeHomeButton();
    }
    return QWidget::event(event);
}

void TitleBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !childAt(event->position().toPoint())) {
        if (QWindow *handle = window()->windowHandle())
            handle->startSystemMove();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TitleBar::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !childAt(event->position().toPoint())) {
        window()->isMaximized() ? window()->showNormal() : window()->showMaximized();
        updateMaximizeIcon();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
