#pragma once

#include "NotificationService.h"

#include <QHash>
#include <QObject>
#include <QString>

namespace moodify {

// Windows toast pop-up for newly arrived bell notifications: headline
// + song/album line, with the notification's cover art as the toast
// image when the source API provided one (fetched through
// ArtworkCache, with a short wait and a text-only fallback).
//
// Sound follows Settings → "Silent notifications"
// (moodify/notifications/silent, default on): silent toasts carry
// <audio silent="true"/> so Windows does not ping. Whether a toast is
// shown at all (pop-ups/announcements settings, app-in-foreground
// suppression) is decided by MainWindow before calling show().
//
// Unpackaged-exe toasts need the app registered with the shell: a
// Start Menu shortcut carrying our AppUserModelID (the same shortcut
// MediaControls creates for the media flyout, upgraded in place with
// the AUMID property). Activation passes --notification-id=<base64url id>
// (see notificationLaunchArgument) as the launch argument; main.cpp routes it (directly, or through the
// single-instance forwarder) to MainWindow::activateNotificationById.
// Best-effort throughout: any failure just logs and leaves the bell
// badge as the only surface. No-op off Windows.
class WindowsToastNotifier : public QObject
{
    Q_OBJECT
public:
    explicit WindowsToastNotifier(QObject *parent = nullptr);

    void show(const NotificationItem &item);

private:
    void showNow(const NotificationItem &item, const QString &artFilePath);
    QString saveArtFile(const QString &key, const QPixmap &pixmap);
    bool ensureRegistered();
    void onArtworkReady(const QString &key);

    bool m_registered = false;
    bool m_failed = false;
    // Items waiting for their cover art to download (art key → item).
    QHash<QString, NotificationItem> m_pendingArt;
};

} // namespace moodify
