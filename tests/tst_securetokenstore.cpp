#include "SecureTokenStore.h"

#include <QtTest>

using namespace moodify;

class TestSecureTokenStore : public QObject
{
    Q_OBJECT

private:
    QString rawStored(const QString &key)
    {
        QSettings settings;
        settings.sync();
        return settings.value(key).toString();
    }

private slots:
    void initTestCase()
    {
        SecureTokenStore::removeSecret(QStringLiteral("test/secret"));
    }

    void cleanupTestCase()
    {
        SecureTokenStore::removeSecret(QStringLiteral("test/secret"));
    }

    void roundTrip()
    {
        const QString secret = QStringLiteral("refresh-token-AbC_123-xyz");
        SecureTokenStore::writeSecret(QStringLiteral("test/secret"), secret);

        const QString stored = rawStored(QStringLiteral("test/secret"));
        QVERIFY(!stored.isEmpty());
        QVERIFY(!stored.contains(secret)); // never at rest in plaintext
#ifdef Q_OS_WIN
        QVERIFY(stored.startsWith(QStringLiteral("dpapi1:")));
        QVERIFY(SecureTokenStore::isAvailable());
#endif
        QCOMPARE(SecureTokenStore::readSecret(QStringLiteral("test/secret")), secret);
    }

    void roundTripUnicodeAndEmpty()
    {
        const QString secret = QStringLiteral("tökén-üñïçødé-🎵");
        SecureTokenStore::writeSecret(QStringLiteral("test/secret"), secret);
        QCOMPARE(SecureTokenStore::readSecret(QStringLiteral("test/secret")), secret);

        SecureTokenStore::writeSecret(QStringLiteral("test/secret"), QString());
        QVERIFY(!QSettings().contains(QStringLiteral("test/secret")));
        QVERIFY(SecureTokenStore::readSecret(QStringLiteral("test/secret")).isEmpty());
    }

    void legacyPlaintextIsMigrated()
    {
        // Simulate a value written by a pre-DPAPI build.
        QSettings().setValue(QStringLiteral("test/secret"), QStringLiteral("legacy-plain"));
        QSettings().sync();

        QCOMPARE(SecureTokenStore::readSecret(QStringLiteral("test/secret")),
                 QStringLiteral("legacy-plain"));
        // First read rewrites it protected; plaintext no longer at rest.
        const QString stored = rawStored(QStringLiteral("test/secret"));
        QVERIFY(stored != QStringLiteral("legacy-plain"));
        QVERIFY(!stored.contains(QStringLiteral("legacy-plain")));
        QCOMPARE(SecureTokenStore::readSecret(QStringLiteral("test/secret")),
                 QStringLiteral("legacy-plain"));
    }

    void undecodableValueReadsEmpty()
    {
        bool ok = true;
        const QString value =
            SecureTokenStore::unprotect(QStringLiteral("dpapi1:!!!not-base64!!!"), &ok);
        QVERIFY(value.isEmpty());
        QVERIFY(!ok);

        // A value protected for another user/machine must not leak out as
        // ciphertext either: garbage that decodes but is not a valid blob
        // takes the same failure path.
        ok = true;
        const QString garbage = SecureTokenStore::unprotect(
            QStringLiteral("dpapi1:") + QString::fromLatin1(QByteArray("garbage").toBase64()),
            &ok);
#ifdef Q_OS_WIN
        QVERIFY(garbage.isEmpty());
        QVERIFY(!ok);
#else
        QVERIFY(!ok);
#endif
    }

    void removeSecretDeletes()
    {
        SecureTokenStore::writeSecret(QStringLiteral("test/secret"), QStringLiteral("x"));
        QVERIFY(QSettings().contains(QStringLiteral("test/secret")));
        SecureTokenStore::removeSecret(QStringLiteral("test/secret"));
        QVERIFY(!QSettings().contains(QStringLiteral("test/secret")));
        QVERIFY(SecureTokenStore::readSecret(QStringLiteral("test/secret")).isEmpty());
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication::setOrganizationName(QStringLiteral("MoodifyTests"));
    QCoreApplication::setApplicationName(QStringLiteral("SecureTokenStoreTest"));
    QCoreApplication app(argc, argv);
    TestSecureTokenStore test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_securetokenstore.moc"
