#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "HomePage.h"
#include "LocalLibrary.h"
#include "MainWindow.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "TrackRegistry.h"
#include "UserProfile.h"

#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace moodify;

// The DJ button is in the library: Home must not show one, and a session saved
// by an earlier version must not come back without a way to leave it.
class TestDjSession : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<LocalLibrary> m_library;
    std::unique_ptr<UserProfile> m_profile;
    std::unique_ptr<AppContext> m_context;

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyDjSessionTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_djsession"));
        QStandardPaths::setTestModeEnabled(true);

        QSettings settings;
        settings.clear();
        // Pin Cloud AI off so the test is hermetic even in release
        // builds that bake in a shared Groq key (default-on there).
        settings.setValue(QStringLiteral("moodify/ai/enabled"), false);
        settings.sync();

        m_library = std::make_unique<LocalLibrary>(m_dir.path() + QStringLiteral("/moodify.db"));
        m_profile = std::make_unique<UserProfile>(m_dir.path() + QStringLiteral("/profile.json"));
        m_context.reset(new AppContext{
            *Backend::instance(),
            *PlayerController::instance(),
            *Navigation::instance(),
            *ArtworkCache::instance(),
            *TrackRegistry::instance(),
            SampleData::instance(),
            *SavedLibrary::instance(),
            *m_library,
            *m_profile,
        });
        QVERIFY(m_context != nullptr);
    }

    void savedSessionIsDropped()
    {
        const QString key = QStringLiteral("moodify/djSession");
        QSettings().setValue(key, QStringLiteral(
            R"({"active":true,"setIndex":0,"sets":[{"name":"On repeat","reasonTag":"on_repeat",)"
            R"("tracks":[{"title":"Rainy Window","artist":"Nova Lane"}]}]})"));
        MainWindow window(*m_context);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(!QSettings().contains(key));
        const auto *home = window.findChild<HomePage *>();
        QVERIFY(home);
        for (const QPushButton *button : home->findChildren<QPushButton *>())
            QVERIFY(button->text() != QLatin1String("DJ"));
    }
};

QTEST_MAIN(TestDjSession)
#include "tst_djsession.moc"
