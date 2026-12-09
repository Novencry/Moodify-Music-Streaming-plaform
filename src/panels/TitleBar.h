#pragma once

#include "NotificationService.h"

#include <QList>
#include <QPointer>
#include <QWidget>

class QAction;
class QEvent;
class QLabel;
class QLineEdit;
class QToolButton;
class QMouseEvent;



class TitleBar : public QWidget
{
    Q_OBJECT
public:
    explicit TitleBar(QWidget *parent = nullptr);

    QLineEdit *searchEdit() const { return m_search; }
    void setBackEnabled(bool enabled);
    void setForwardEnabled(bool enabled);
    // Replaces the bell popover's contents with the service's current
    // notifications and syncs the unread badge on the bell button.
    void setNotifications(const QList<moodify::NotificationItem> &items);
    // Persistent profile display name (UserProfile); drives the
    // profile tooltip and the account popover header.
    void setProfileName(const QString &name);
    // Settings → Display → announcements: hides the bell entirely
    // while off.
    void setNotificationsEnabled(bool enabled);
    // Narrow windows: hide the theme and friend-activity buttons, let search shrink.
    void setCompact(bool compact);

signals:
    void backClicked();
    void forwardClicked();
    void homeClicked();
    void searchChanged(const QString &text);
    void profileActionRequested(const QString &action);
    void friendActivityToggled(bool enabled);
    void themeModeChanged();
    // A notification row was clicked; MainWindow marks it read and
    // navigates (album page / search / update check) by category.
    void notificationActivated(const moodify::NotificationItem &item);
    void markAllNotificationsRead();
    // The bell popover was opened; MainWindow triggers a fresh fetch.
    void notificationsOpened();

protected:
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QToolButton *makeButton(const QString &iconName, const QString &tooltip, int size = 16);
    void buildProfileMenu();
    void buildNotificationsMenu();
    // Shared glass-popup plumbing (position/clamp, frosted backdrop,
    // fade+slide entrance, anchor toggle): builds nothing itself, the
    // build*Menu() functions fill the popup before handing it over.
    void showGlassPopup(QToolButton *anchor, QWidget *popup);
    void updateNotificationBadge(bool animatePop);
    void updateMaximizeIcon();
    void refreshThemeButton();

    QLineEdit *m_search = nullptr;
    QAction *m_searchAction = nullptr;
    QToolButton *m_back = nullptr;
    QToolButton *m_forward = nullptr;
    QToolButton *m_friends = nullptr;
    QToolButton *m_themeButton = nullptr;
    QToolButton *m_bell = nullptr;
    QToolButton *m_profile = nullptr;
    QToolButton *m_maximize = nullptr;
    QLabel *m_notifBadge = nullptr;
    QList<moodify::NotificationItem> m_notifications;
    int m_unreadCount = 0;
    QPointer<QWidget> m_openPopup;
    QPointer<QToolButton> m_popupAnchor;
    qint64 m_popupClosedMs = 0;
    QString m_profileName;
};
