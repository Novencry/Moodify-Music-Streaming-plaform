#include "TitleBar.h"

#include "Theme.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QToolButton>
#include <QWindow>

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
    QToolButton *home = makeButton(QStringLiteral("home"), QStringLiteral("Home"));
    layout->addWidget(m_back);
    layout->addWidget(m_forward);
    layout->addWidget(home);
    layout->addSpacing(8);
    layout->addStretch(1);

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("GlobalSearch"));
    m_search->setPlaceholderText(QStringLiteral("What do you want to play?"));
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

    QToolButton *bell = makeButton(QStringLiteral("bell"), QStringLiteral("Notifications"));
    bell->setPopupMode(QToolButton::InstantPopup);
    QMenu *notifications = new QMenu(bell);
    notifications->addAction(QStringLiteral("New release from Nova Lane"));
    notifications->addAction(QStringLiteral("Chill Vibes was updated"));
    notifications->addAction(QStringLiteral("Your friend started listening"));
    notifications->addSeparator();
    notifications->addAction(QStringLiteral("Mark all as read"));
    bell->setMenu(notifications);

    m_friends = makeButton(QStringLiteral("friends"), QStringLiteral("Friend Activity"));
    m_friends->setCheckable(true);

    QToolButton *profile = makeButton(QStringLiteral("user"), QStringLiteral("Alex Morgan"));
    profile->setPopupMode(QToolButton::InstantPopup);
    QMenu *profileMenu = new QMenu(profile);
    for (const QString &entry : {QStringLiteral("Account"), QStringLiteral("Profile"),
                                 QStringLiteral("Settings"), QStringLiteral("Log out")}) {
        QAction *action = profileMenu->addAction(entry);
        connect(action, &QAction::triggered, this, [this, entry] {
            emit profileActionRequested(entry);
        });
    }
    profile->setMenu(profileMenu);

    layout->addWidget(m_themeButton);
    layout->addWidget(bell);
    layout->addWidget(m_friends);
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
    connect(home, &QToolButton::clicked, this, &TitleBar::homeClicked);
    connect(m_search, &QLineEdit::textChanged, this, &TitleBar::searchChanged);
    connect(m_friends, &QToolButton::toggled, this, &TitleBar::friendActivityToggled);
    connect(minimize, &QToolButton::clicked, this, [this] { window()->showMinimized(); });
    connect(m_maximize, &QToolButton::clicked, this, [this] {
        window()->isMaximized() ? window()->showNormal() : window()->showMaximized();
        updateMaximizeIcon();
    });
    connect(close, &QToolButton::clicked, this, [this] { window()->close(); });

    setBackEnabled(false);
    setForwardEnabled(false);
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
    const Theme::ThemeMode mode = Theme::themeMode();
    const char *icon = mode == Theme::ThemeMode::Dark   ? "moon"
                       : mode == Theme::ThemeMode::Light ? "sun"
                                                         : "contrast";
    m_themeButton->setIcon(Theme::icon(QLatin1String(icon), Theme::text(), 16));
    m_themeButton->setToolTip(mode == Theme::ThemeMode::Dark
                                  ? QStringLiteral("Theme: Pure Dark — click for Light")
                              : mode == Theme::ThemeMode::Light
                                  ? QStringLiteral("Theme: Light — click for Dynamic (auto from artwork)")
                                  : QStringLiteral("Theme: Dynamic (auto from artwork) — click for Pure Dark"));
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

bool TitleBar::event(QEvent *event)
{
    if (event->type() == QEvent::StyleChange && m_searchAction) {
        m_searchAction->setIcon(Theme::icon(
            QStringLiteral("search"),
            Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E), 16));
        refreshThemeButton();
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
