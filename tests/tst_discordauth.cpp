#include "DiscordRichPresence.h"
#include "SecureTokenStore.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

using namespace moodify;

namespace {
const QString kAppId = QStringLiteral("123456789012345678");
const QString kStateKey = QStringLiteral("discord/authState");
const QString kVerifierKey = QStringLiteral("discord/authVerifier");
const QString kFailurePrefix = QStringLiteral("Discord authorization failed: ");

QUrl callback(const QString &scheme, const QString &path, const QString &query)
{
    return QUrl(QStringLiteral("%1:%2?%3").arg(scheme, path, query));
}
}

class TestDiscordAuth : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_settingsDir;

    void seedPending(const QString &state)
    {
        SecureTokenStore::writeSecret(kStateKey, state);
        SecureTokenStore::writeSecret(kVerifierKey, QStringLiteral("verifier-value"));
    }

    void clearPending()
    {
        SecureTokenStore::removeSecret(kStateKey);
        SecureTokenStore::removeSecret(kVerifierKey);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_settingsDir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyTests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_discordauth"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                           m_settingsDir.path());
        clearPending();
    }

    void cleanupTestCase() { clearPending(); }

    void init() { clearPending(); }

    void applicationIdValidation()
    {
        QVERIFY(DiscordRichPresence::isValidApplicationId(QStringLiteral("12345678901234567")));
        QVERIFY(DiscordRichPresence::isValidApplicationId(QStringLiteral("12345678901234567890")));
        QVERIFY(DiscordRichPresence::isValidApplicationId(
            QString::fromLatin1(DiscordRichPresence::kDefaultApplicationId)));

        QVERIFY(!DiscordRichPresence::isValidApplicationId(QString()));
        QVERIFY(!DiscordRichPresence::isValidApplicationId(QStringLiteral("1234567890123456")));
        QVERIFY(!DiscordRichPresence::isValidApplicationId(QStringLiteral("123456789012345678901")));
        QVERIFY(!DiscordRichPresence::isValidApplicationId(QStringLiteral("12345678901234567a")));
        QVERIFY(!DiscordRichPresence::isValidApplicationId(QStringLiteral("123456789012345678\n")));
        QVERIFY(!DiscordRichPresence::isValidApplicationId(QStringLiteral(" 123456789012345678")));
        QVERIFY(!DiscordRichPresence::isValidApplicationId(
            QStringLiteral("12345678901234567\" -platformpluginpath x")));
    }

    void setApplicationIdRejectsInvalid()
    {
        DiscordRichPresence discord;
        QSignalSpy failed(&discord, &DiscordRichPresence::authFailed);
        const QString before = discord.applicationId();

        QVERIFY(!discord.setApplicationId(QStringLiteral("not-an-id")));
        QCOMPARE(discord.applicationId(), before);
        QCOMPARE(failed.count(), 1);

        QVERIFY(discord.setApplicationId(kAppId));
        QCOMPARE(discord.applicationId(), kAppId);
        QVERIFY(discord.setApplicationId(QString()));
        QCOMPARE(discord.applicationId(),
                 QString::fromLatin1(DiscordRichPresence::kDefaultApplicationId));
        QCOMPARE(failed.count(), 1);
    }

    void wrongStateKeepsPendingSignIn()
    {
        seedPending(QStringLiteral("expected-state"));
        DiscordRichPresence discord;
        QVERIFY(discord.setApplicationId(kAppId));
        QSignalSpy failed(&discord, &DiscordRichPresence::authFailed);

        discord.completeAuthRedirect(callback(QStringLiteral("discord-") + kAppId,
                                              QStringLiteral("/authorize/callback"),
                                              QStringLiteral("error=access_denied&state=forged")));
        discord.completeAuthRedirect(callback(QStringLiteral("discord-") + kAppId,
                                              QStringLiteral("/authorize/callback"),
                                              QStringLiteral("error=access_denied")));

        QCOMPARE(failed.count(), 0);
        QCOMPARE(SecureTokenStore::readSecret(kStateKey), QStringLiteral("expected-state"));
        QCOMPARE(SecureTokenStore::readSecret(kVerifierKey), QStringLiteral("verifier-value"));
    }

    void callbackWithoutPendingSignInIsIgnored()
    {
        DiscordRichPresence discord;
        QVERIFY(discord.setApplicationId(kAppId));
        QSignalSpy failed(&discord, &DiscordRichPresence::authFailed);

        discord.completeAuthRedirect(callback(QStringLiteral("discord-") + kAppId,
                                              QStringLiteral("/authorize/callback"),
                                              QStringLiteral("error=access_denied&state=")));
        QCOMPARE(failed.count(), 0);
    }

    void wrongSchemeOrPathKeepsPendingSignIn()
    {
        seedPending(QStringLiteral("expected-state"));
        DiscordRichPresence discord;
        QVERIFY(discord.setApplicationId(kAppId));
        QSignalSpy failed(&discord, &DiscordRichPresence::authFailed);
        const QString query = QStringLiteral("error=access_denied&state=expected-state");

        discord.completeAuthRedirect(callback(QStringLiteral("discord-999999999999999999"),
                                              QStringLiteral("/authorize/callback"), query));
        discord.completeAuthRedirect(callback(QStringLiteral("https"),
                                              QStringLiteral("/authorize/callback"), query));
        discord.completeAuthRedirect(callback(QStringLiteral("discord-") + kAppId,
                                              QStringLiteral("/authorize/other"), query));
        discord.completeAuthRedirect(callback(QStringLiteral("discord-") + kAppId,
                                              QStringLiteral("//evil/authorize/callback"), query));
        discord.completeAuthRedirect(QUrl());

        QCOMPARE(failed.count(), 0);
        QCOMPARE(SecureTokenStore::readSecret(kStateKey), QStringLiteral("expected-state"));
    }

    void matchingStateErrorIsCappedAndClearsPending()
    {
        seedPending(QStringLiteral("expected-state"));
        DiscordRichPresence discord;
        QVERIFY(discord.setApplicationId(kAppId));
        QSignalSpy failed(&discord, &DiscordRichPresence::authFailed);

        const QString description = QString(500, QLatin1Char('a'));
        discord.completeAuthRedirect(callback(
            QStringLiteral("DISCORD-") + kAppId, QStringLiteral("/authorize/callback"),
            QStringLiteral("error=access_denied&state=expected-state&error_description=%1")
                .arg(description)));

        QCOMPARE(failed.count(), 1);
        const QString message = failed.at(0).at(0).toString();
        QCOMPARE(message, kFailurePrefix + QString(200, QLatin1Char('a')));
        QVERIFY(SecureTokenStore::readSecret(kStateKey).isEmpty());
        QVERIFY(SecureTokenStore::readSecret(kVerifierKey).isEmpty());
    }

    void errorDescriptionControlCharactersAreStripped()
    {
        seedPending(QStringLiteral("expected-state"));
        DiscordRichPresence discord;
        QVERIFY(discord.setApplicationId(kAppId));
        QSignalSpy failed(&discord, &DiscordRichPresence::authFailed);

        discord.completeAuthRedirect(callback(
            QStringLiteral("discord-") + kAppId, QStringLiteral("/authorize/callback"),
            QStringLiteral("state=expected-state&error_description=bad%0Aline%00%1B%E2%80%AEend")));

        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), kFailurePrefix + QStringLiteral("bad line end"));
    }
};

QTEST_MAIN(TestDiscordAuth)
#include "tst_discordauth.moc"
