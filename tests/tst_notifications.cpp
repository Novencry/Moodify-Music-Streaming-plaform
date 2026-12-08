#include "NotificationService.h"

#include <QtTest>

using namespace moodify;

namespace {

const char *kItemsKey = "moodify/notifications/items";
const char *kSeenChartKey = "moodify/notifications/seenChart";
const char *kSeenNumberOnesKey = "moodify/notifications/seenNumberOnes";
const char *kSeenReleasesKey = "moodify/notifications/seenReleases";
const char *kChartNumberOneKey = "moodify/notifications/chartNumberOne";

void clearStored()
{
    QSettings settings;
    settings.remove(QLatin1String(kItemsKey));
    settings.remove(QLatin1String(kSeenChartKey));
    settings.remove(QLatin1String(kSeenNumberOnesKey));
    settings.remove(QLatin1String(kSeenReleasesKey));
    settings.remove(QLatin1String(kChartNumberOneKey));
    settings.sync();
}

NotificationItem makeItem(const QString &id, NotificationCategory category)
{
    NotificationItem item;
    item.id = id;
    item.category = category;
    item.title = QStringLiteral("Title %1").arg(id);
    item.subtitle = QStringLiteral("Subtitle %1").arg(id);
    item.target = QStringLiteral("Target %1").arg(id);
    item.artist = QStringLiteral("Artist %1").arg(id);
    item.artworkUrl = QStringLiteral("https://example.invalid/art.jpg");
    item.createdSecs = 1700000000;
    return item;
}

} // namespace

class TestNotifications : public QObject
{
    Q_OBJECT

private slots:
    void launchArgumentSurvivesWindowsSplitting()
    {
        const QStringList ids = {
            QStringLiteral("chart1:id:1700000000"),
            QStringLiteral("chart1:espresso | sabrina carpenter"),
            QStringLiteral("release:Beyoncé \"Cowboy Carter\" & Co | 2024"),
            QStringLiteral("x"),
            QStringLiteral("  leading and trailing  "),
        };
        for (const QString &id : ids) {
            const QString argument = notificationLaunchArgument(id);
            QVERIFY(argument.startsWith(QStringLiteral("--notification-id=")));
            const QString payload = argument.mid(int(qstrlen(kNotificationLaunchPrefix)));
            QVERIFY2(!payload.isEmpty(), qPrintable(id));
            // One shell token, safe in an XML attribute: nothing Windows splits on.
            static const QRegularExpression token(QStringLiteral("^[A-Za-z0-9_-]+$"));
            QVERIFY2(token.match(payload).hasMatch(), qPrintable(argument));
            QCOMPARE(notificationIdFromLaunchArgument(argument), id);
        }
    }

    void launchArgumentRejectsMalformedInput()
    {
        QVERIFY(notificationIdFromLaunchArgument(QString()).isEmpty());
        QVERIFY(notificationIdFromLaunchArgument(QStringLiteral("chart1:abc")).isEmpty());
        QVERIFY(notificationIdFromLaunchArgument(QStringLiteral("--other=Y2hhcnQx")).isEmpty());
        QVERIFY(notificationIdFromLaunchArgument(QStringLiteral("--notification-id=")).isEmpty());
        // Not base64url: spaces, '|' and '=' padding are never produced by the encoder.
        QVERIFY(notificationIdFromLaunchArgument(
                    QStringLiteral("--notification-id=chart1: a | b")).isEmpty());
        QVERIFY(notificationIdFromLaunchArgument(
                    QStringLiteral("--notification-id=Y2hhcnQx!!")).isEmpty());
    }

    void initTestCase()
    {
        // Default QSettings is only valid once an organization/app
        // name exists (the real app sets both in main.cpp).
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyTests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_notifications"));
        clearStored();
    }

    void cleanupTestCase()
    {
        clearStored();
    }

    void init()
    {
        clearStored();
    }

    void addAndCountUnread()
    {
        NotificationService service(nullptr);
        QCOMPARE(service.unreadCount(), 0);
        QVERIFY(service.notifications().isEmpty());

        QSignalSpy changedSpy(&service, &NotificationService::notificationsChanged);
        QSignalSpy unreadSpy(&service, &NotificationService::unreadCountChanged);

        service.addNotification(makeItem(QStringLiteral("release:1"),
                                         NotificationCategory::NewRelease));
        service.addNotification(makeItem(QStringLiteral("chart1:id:9"),
                                         NotificationCategory::TopChart));

        QCOMPARE(service.notifications().size(), 2);
        QCOMPARE(service.unreadCount(), 2);
        // Newest first.
        QCOMPARE(service.notifications().at(0).id, QStringLiteral("chart1:id:9"));
        QCOMPARE(changedSpy.count(), 2);
        QCOMPARE(unreadSpy.count(), 2);
        QCOMPARE(unreadSpy.at(1).at(0).toInt(), 2);
    }

    void duplicateIdsAreIgnored()
    {
        NotificationService service(nullptr);
        service.addNotification(makeItem(QStringLiteral("release:1"),
                                         NotificationCategory::NewRelease));
        service.addNotification(makeItem(QStringLiteral("release:1"),
                                         NotificationCategory::TopChart));
        QCOMPARE(service.notifications().size(), 1);
        QCOMPARE(service.notifications().first().category,
                 NotificationCategory::NewRelease);

        // Empty ids never notify.
        service.addNotification(makeItem(QString(), NotificationCategory::NewRelease));
        QCOMPARE(service.notifications().size(), 1);
    }

    void markReadAndAllRead()
    {
        NotificationService service(nullptr);
        service.addNotification(makeItem(QStringLiteral("a"), NotificationCategory::TopChart));
        service.addNotification(makeItem(QStringLiteral("b"), NotificationCategory::NewRelease));
        QCOMPARE(service.unreadCount(), 2);

        service.markRead(QStringLiteral("b"));
        QCOMPARE(service.unreadCount(), 1);

        service.markRead(QStringLiteral("missing")); // no-op, no crash
        QCOMPARE(service.unreadCount(), 1);

        service.markAllRead();
        QCOMPARE(service.unreadCount(), 0);
        for (const NotificationItem &item : service.notifications())
            QVERIFY(item.read);
    }

    void updateNotificationDedupesByVersion()
    {
        QSettings().setValue(QStringLiteral("moodify/settings/announcements"), true);
        NotificationService service(nullptr);
        service.addUpdateNotification(QStringLiteral("2.1.0"));
        service.addUpdateNotification(QStringLiteral("2.1.0"));
        service.addUpdateNotification(QStringLiteral("2.2.0"));
        QCOMPARE(service.notifications().size(), 2);
        QCOMPARE(service.notifications().at(1).id, QStringLiteral("update:2.1.0"));
        QCOMPARE(service.notifications().first().title,
                 QStringLiteral("Moodify 2.2.0 is available"));
    }

    void itemsPersistAcrossInstances()
    {
        {
            NotificationService service(nullptr);
            service.addNotification(makeItem(QStringLiteral("release:42"),
                                             NotificationCategory::NewRelease));
            service.addNotification(makeItem(QStringLiteral("chart-entry:id:7"),
                                             NotificationCategory::TopChart));
            service.markRead(QStringLiteral("release:42"));
        }
        QVERIFY(!QSettings().value(QLatin1String(kItemsKey)).toString().isEmpty());
        NotificationService reloaded(nullptr);
        QCOMPARE(reloaded.notifications().size(), 2);
        QCOMPARE(reloaded.unreadCount(), 1);
        const NotificationItem &release = reloaded.notifications().at(1);
        QCOMPARE(release.id, QStringLiteral("release:42"));
        QCOMPARE(release.category, NotificationCategory::NewRelease);
        QCOMPARE(release.target, QStringLiteral("Target release:42"));
        QCOMPARE(release.artworkUrl, QStringLiteral("https://example.invalid/art.jpg"));
        QVERIFY(release.read);
        QCOMPARE(release.createdSecs, qint64(1700000000));
    }

    void categoryTitles()
    {
        QCOMPARE(NotificationService::categoryTitle(NotificationCategory::NewRelease),
                 QStringLiteral("New releases"));
        QCOMPARE(NotificationService::categoryTitle(NotificationCategory::TopChart),
                 QStringLiteral("Top charts"));
        QCOMPARE(NotificationService::categoryTitle(NotificationCategory::AppUpdate),
                 QStringLiteral("App updates"));
    }

    void refreshWithoutNetworkIsNoOp()
    {
        NotificationService service(nullptr);
        service.refresh(); // must not crash or invent items
        QVERIFY(service.notifications().isEmpty());
    }
};

QTEST_MAIN(TestNotifications)
#include "tst_notifications.moc"
