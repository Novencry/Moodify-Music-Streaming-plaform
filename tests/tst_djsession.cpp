#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "ListeningStats.h"
#include "LocalLibrary.h"
#include "MainWindow.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "TrackRegistry.h"
#include "UserProfile.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace moodify;

// DJ session smoke test: seeds a throwaway profile with real qualified
// plays + liked songs, builds the actual MainWindow offscreen, clicks
// the Home DJ button, and verifies the observable session behavior —
// a stats-grounded spoken intro as status text, the first set playing,
// and a second click hard-resetting (theme skip logged, next set's
// intro, persisted set index advanced). Audio resolution is async and
// irrelevant here; no network is required (Cloud AI pinned off).
class TestDjSession : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<LocalLibrary> m_library;
    std::unique_ptr<UserProfile> m_profile;
    std::unique_ptr<AppContext> m_context;

    static Track makeTrack(const QString &title, const QString &artist)
    {
        Track track;
        track.source = TrackSource::YouTube;
        track.id = QStringLiteral("yt-") + title;
        track.title = title;
        track.artist = artist;
        track.album = QStringLiteral("Album");
        track.genre = QStringLiteral("indie");
        track.durationSec = 200;
        return track;
    }

    static QPushButton *djButton(QWidget &root)
    {
        for (QPushButton *button : root.findChildren<QPushButton *>()) {
            if (button->accessibleName() == QLatin1String("DJ announcements"))
                return button;
        }
        return nullptr;
    }

    void recordPlays(const Track &track, int count)
    {
        ListeningStats *stats = m_context->playerController.listeningStats();
        QVERIFY(stats != nullptr);
        for (int i = 0; i < count; ++i) {
            stats->recordStart(track);
            stats->finalizeCurrent(true, 1.0); // completed => qualified play
        }
    }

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

    void djButtonStartsSessionAndHardResets()
    {
        // Seed: a recent top track (6 qualified plays), two more recent
        // favorites, unheard deep cuts by the top artist, and liked
        // tracks never played — enough for several DJ sets.
        const Track rainy = makeTrack(QStringLiteral("Rainy Window"), QStringLiteral("Nova Lane"));
        const Track highway = makeTrack(QStringLiteral("Highway Run"), QStringLiteral("Echo Harbor"));
        const Track beast = makeTrack(QStringLiteral("Beast Mode"), QStringLiteral("Iron Wake"));
        const int playlistId = m_library->createPlaylist(QStringLiteral("Seed Mix"));
        QVERIFY(playlistId > 0);
        QVERIFY(m_library->addTrack(playlistId, rainy));
        QVERIFY(m_library->addTrack(playlistId, highway));
        QVERIFY(m_library->addTrack(playlistId, beast));
        for (int i = 1; i <= 4; ++i) {
            QVERIFY(m_library->addTrack(
                playlistId,
                makeTrack(QStringLiteral("Nova Deep Cut %1").arg(i), QStringLiteral("Nova Lane"))));
            const Track loved = makeTrack(QStringLiteral("Loved One %1").arg(i),
                                          QStringLiteral("Someone Else %1").arg(i));
            QVERIFY(m_library->addTrack(playlistId, loved));
            QVERIFY(m_library->setLiked(loved, true));
        }
        recordPlays(rainy, 6);
        recordPlays(highway, 4);
        recordPlays(beast, 3);

        MainWindow window(*m_context);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        QPushButton *button = djButton(window);
        QVERIFY2(button != nullptr, "DJ button not found on Home");

        PlayerController &controller = m_context->playerController;
        QSignalSpy statusSpy(&controller, &PlayerController::statusChanged);

        // First click: session starts, intro line announced, first
        // track of the on-repeat set is current.
        QTest::mouseClick(button, Qt::LeftButton, {}, button->rect().center());
        QVERIFY(!statusSpy.isEmpty());
        const QString intro = statusSpy.last().first().toString();
        QVERIFY2(intro.contains(QStringLiteral("Rainy Window")),
                 qPrintable(QStringLiteral("unexpected DJ intro: %1").arg(intro)));
        QVERIFY2(intro.contains(QStringLiteral("on repeat")),
                 qPrintable(QStringLiteral("unexpected DJ intro: %1").arg(intro)));
        QCOMPARE(controller.currentTrack().title, QStringLiteral("Rainy Window"));
        QVERIFY(button->isChecked());

        // Session persisted with at least two sets, first is on_repeat.
        const QJsonObject session = QJsonDocument::fromJson(
            QSettings().value(QStringLiteral("moodify/djSession")).toString().toUtf8())
                                        .object();
        QVERIFY(session.value(QStringLiteral("active")).toBool());
        const QJsonArray sets = session.value(QStringLiteral("sets")).toArray();
        QVERIFY2(sets.size() >= 2, "expected at least two DJ sets");
        QCOMPARE(session.value(QStringLiteral("setIndex")).toInt(), 0);
        QCOMPARE(sets.first().toObject().value(QStringLiteral("reasonTag")).toString(),
                 QStringLiteral("on_repeat"));

        // Second click: hard reset — skip logged for on_repeat, next
        // set's intro announced, playback moved to a different track.
        statusSpy.clear();
        QTest::mouseClick(button, Qt::LeftButton, {}, button->rect().center());
        QVERIFY(!statusSpy.isEmpty());
        QVERIFY(controller.currentTrack().title != rainy.title);

        const QJsonObject skips = QJsonDocument::fromJson(
            QSettings().value(QStringLiteral("moodify/djThemeSkips")).toString().toUtf8())
                                    .object();
        QVERIFY2(skips.value(QStringLiteral("on_repeat")).toInt() >= 1,
                 "hard reset must log a theme skip");

        const QJsonObject sessionAfter = QJsonDocument::fromJson(
            QSettings().value(QStringLiteral("moodify/djSession")).toString().toUtf8())
                                         .object();
        QCOMPARE(sessionAfter.value(QStringLiteral("setIndex")).toInt(), 1);
    }
};

QTEST_MAIN(TestDjSession)
#include "tst_djsession.moc"
