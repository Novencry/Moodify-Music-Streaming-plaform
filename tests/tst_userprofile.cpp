#include "UserProfile.h"

#include <QtTest>

using namespace moodify;

class TestUserProfile : public QObject
{
    Q_OBJECT

private slots:
    void defaultsToYou()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        UserProfile profile(dir.path() + QStringLiteral("/profile.json"));
        QCOMPARE(profile.displayName(), QStringLiteral("You"));
        QVERIFY(profile.localName().isEmpty());
        QVERIFY(profile.bio().isEmpty());
        QVERIFY(profile.avatarPath().isEmpty());
        QVERIFY(profile.createdAt() == 0);
    }

    void persistsNameBioAndSpotifyFallback()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/profile.json");
        {
            UserProfile profile(path);
            profile.setSpotifyName(QStringLiteral("Sam Spotify"));
            QCOMPARE(profile.displayName(), QStringLiteral("Sam Spotify"));

            profile.setDisplayName(QStringLiteral("  Sam  "));
            QCOMPARE(profile.displayName(), QStringLiteral("Sam"));
            QCOMPARE(profile.localName(), QStringLiteral("Sam"));
            profile.setBio(QStringLiteral("listens a lot"));
            QVERIFY(profile.createdAt() > 0);

            // Clearing the local name falls back to the Spotify name.
            profile.setDisplayName(QString());
            QCOMPARE(profile.displayName(), QStringLiteral("Sam Spotify"));

            profile.clearSpotifyName();
            QCOMPARE(profile.displayName(), QStringLiteral("You"));
        }
        {
            UserProfile reloaded(path);
            QCOMPARE(reloaded.bio(), QStringLiteral("listens a lot"));
            QCOMPARE(reloaded.displayName(), QStringLiteral("You"));
            QVERIFY(reloaded.createdAt() > 0);
        }
    }

    void avatarRoundTripsToDisk()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/profile.json");
        {
            UserProfile profile(path);
            QPixmap pixmap(24, 24);
            pixmap.fill(Qt::red);
            profile.setAvatar(pixmap);
            QVERIFY(!profile.avatarPath().isEmpty());
            QVERIFY(!profile.avatar().isNull());
            QCOMPARE(profile.avatar().size(), pixmap.size());
        }
        {
            UserProfile reloaded(path);
            QVERIFY(!reloaded.avatar().isNull());
            reloaded.clearAvatar();
            QVERIFY(reloaded.avatarPath().isEmpty());
            QVERIFY(reloaded.avatar().isNull());
        }
    }
};

int main(int argc, char *argv[])
{
    // QGuiApplication (not QCoreApplication): the avatar test uses QPixmap.
    QGuiApplication app(argc, argv);
    TestUserProfile test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_userprofile.moc"
