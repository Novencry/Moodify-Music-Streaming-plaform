#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "LocalLibrary.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "PlaylistPage.h"
#include "ProfilePage.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "TrackRegistry.h"
#include "UserProfile.h"

#include <QLabel>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace moodify;

// Smoke test for the AppContext injection seam: the migrated widget tree
// (pages/panels/widgets) takes its services from the bundle instead of
// calling ::instance(). This builds a bundle exactly like main() does —
// except LocalLibrary and UserProfile, which point at temporary files —
// and verifies that two migrated pages render data that only exists in
// those injected instances. Everything the bundle points at the
// singletons for goes through QStandardPaths test mode (set in
// initTestCase before any singleton is created), so no real user data,
// settings, or library is touched, and no network or audio playback is
// started: the pages are only constructed and shown offscreen.
class TestAppContext : public QObject
{
    Q_OBJECT

    // Declared in destruction-safe order: the context and the injected
    // services are destroyed before the temporary directory goes away.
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
        track.durationSec = 180;
        return track;
    }

    static bool hasLabelWithText(const QWidget &root, const QString &text)
    {
        const auto labels = root.findChildren<QLabel *>();
        return std::any_of(labels.cbegin(), labels.cend(),
                           [&text](const QLabel *label) { return label->text() == text; });
    }

    static bool hasLabelContaining(const QWidget &root, const QString &needle)
    {
        const auto labels = root.findChildren<QLabel *>();
        return std::any_of(labels.cbegin(), labels.cend(), [&needle](const QLabel *label) {
            return label->text().contains(needle);
        });
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());

        // Redirect every QStandardPaths/QSettings-backed singleton store
        // (Backend caches, PlayerController play history/stats, artwork
        // cache, saved library) under a qttest directory, and use a
        // throwaway settings organization, before any of them is created.
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyAppContextTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_appcontext"));
        QStandardPaths::setTestModeEnabled(true);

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

    void profilePageUsesInjectedProfileAndLibrary()
    {
        m_profile->setDisplayName(QStringLiteral("Injected Tester"));
        m_profile->setBio(QStringLiteral("bio from the injected profile"));

        const int playlistId = m_library->createPlaylist(QStringLiteral("Injected Mix"));
        QVERIFY2(playlistId > 0, "temp-library playlist creation failed");
        QVERIFY(m_library->addTrack(playlistId, makeTrack(QStringLiteral("One"), QStringLiteral("A"))));
        QVERIFY(m_library->addTrack(playlistId, makeTrack(QStringLiteral("Two"), QStringLiteral("B"))));
        QVERIFY(m_library->setLiked(makeTrack(QStringLiteral("Liked"), QStringLiteral("C")), true));

        ProfilePage page(*m_context);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));

        // Header identity comes from the injected UserProfile...
        QVERIFY2(hasLabelWithText(page, QStringLiteral("Injected Tester")),
                 "ProfilePage did not show the injected profile's display name");
        QVERIFY2(hasLabelWithText(page, QStringLiteral("bio from the injected profile")),
                 "ProfilePage did not show the injected profile's bio");
        // ...and the header stats count the injected library's contents.
        QVERIFY2(hasLabelContaining(page, QStringLiteral("1 playlists")),
                 "ProfilePage stats did not count the injected library's playlist");
        QVERIFY2(hasLabelContaining(page, QStringLiteral("1 liked songs")),
                 "ProfilePage stats did not count the injected library's liked track");
    }

    void playlistPageUsesInjectedLibrary()
    {
        const int playlistId = m_library->createPlaylist(QStringLiteral("Second Mix"));
        QVERIFY2(playlistId > 0, "temp-library playlist creation failed");
        QVERIFY(m_library->addTrack(playlistId, makeTrack(QStringLiteral("Alpha"), QStringLiteral("A"))));
        QVERIFY(m_library->addTrack(playlistId, makeTrack(QStringLiteral("Beta"), QStringLiteral("B"))));

        PlaylistInfo info;
        info.id = playlistId;
        info.title = QStringLiteral("Second Mix");
        info.creator = QStringLiteral("Injected Tester");
        info.tracks = m_context->localLibrary.tracks(playlistId);

        PlaylistPage page(*m_context, info);
        page.setLocalPlaylistId(playlistId);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));

        QCOMPARE(page.trackCount(), 2);
        QCOMPARE(m_context->localLibrary.tracks(playlistId).size(), 2);
    }
};

QTEST_MAIN(TestAppContext)
#include "tst_appcontext.moc"
