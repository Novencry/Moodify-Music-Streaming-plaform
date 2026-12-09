#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "DiagnosticsReporter.h"
#include "DspEngine.h"
#include "Player.h"
#include "LocalLibrary.h"
#include "Navigation.h"
#include "PlayerBar.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "ShortcutSettings.h"
#include "Theme.h"
#include "TrackRegistry.h"
#include "UserProfile.h"

#include <QDir>
#include <QJsonObject>
#include <QPushButton>
#include <QSettings>
#ifdef MOODIFY_TTS
#include <QTextToSpeech>
#endif
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

#include <memory>

using namespace moodify;

// Accessibility plumbing: Theme font scaling + high-contrast palette,
// shortcut persistence, and accessible names on the player bar controls.
// The context follows tst_appcontext's pattern (test-mode singletons +
// temp-path library/profile) so PlayerBar can be constructed offscreen.
class TestAccessibility : public QObject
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
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyAccessibilityTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_accessibility"));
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

    void cleanupTestCase()
    {
        Theme::setFontScale(1.0);
        Theme::setThemeMode(Theme::ThemeMode::Dynamic);
        Theme::applyIdleTheme();
    }

    void fontScaleApplies()
    {
        Theme::setFontScale(1.25);
        QCOMPARE(Theme::font(20).pixelSize(), 25);
        Theme::setFontScale(0.85);
        QCOMPARE(Theme::font(20).pixelSize(), 17);
        Theme::setFontScale(1.0);
        QCOMPARE(Theme::font(20).pixelSize(), 20);
    }

    void highContrastPalette()
    {
        Theme::setThemeMode(Theme::ThemeMode::HighContrast);
        QVERIFY(Theme::highContrast());
        QVERIFY(Theme::darkMode());
        QCOMPARE(Theme::background(), QColor(0, 0, 0));
        QCOMPARE(Theme::text(), QColor(0xFF, 0xFF, 0xFF));
        QCOMPARE(Theme::surface().alpha(), 255);

        Theme::setThemeMode(Theme::ThemeMode::Dynamic);
        QVERIFY(!Theme::highContrast());
        Theme::applyIdleTheme();
    }

    void shortcutsPersistAndReset()
    {
        QSettings().remove(QStringLiteral("moodify/shortcuts/nextTrack"));
        QSettings().sync();
        QCOMPARE(shortcutSequenceFor(QStringLiteral("nextTrack")),
                 QKeySequence(QKeySequence::Forward));

        setShortcutSequence(QStringLiteral("nextTrack"), QKeySequence(QStringLiteral("Ctrl+Shift+End")));
        QCOMPARE(shortcutSequenceFor(QStringLiteral("nextTrack")),
                 QKeySequence(QStringLiteral("Ctrl+Shift+End")));

        // An explicit empty sequence unbinds (does not fall back).
        setShortcutSequence(QStringLiteral("nextTrack"), QKeySequence());
        QVERIFY(shortcutSequenceFor(QStringLiteral("nextTrack")).isEmpty());
    }

    void eqMixHonorsPowerToggle()
    {
        // Regression: with the DSP pipeline running for loudnorm, the
        // mix applied EQ gains even when the user toggled EQ off.
        const std::array<double, DspMix::kBandCount> gains = {12, 12, 12, 12, 12, 12, 12, 12, 12, 12};

        const DspMix on = makeDspMix(true, false, false, 6.0, gains, 40.0f, false, 3000);
        QVERIFY(on.applyEq);
        QVERIFY(on.preampGain > 1.9);

        const DspMix off = makeDspMix(false, false, false, 6.0, gains, 40.0f, false, 3000);
        QVERIFY(!off.applyEq);
        QCOMPARE(off.preampGain, 1.0);

        const DspMix system = makeDspMix(true, true, false, 6.0, gains, 40.0f, false, 3000);
        QVERIFY(!system.applyEq);
        QCOMPARE(system.preampGain, 1.0);

        // The Player state toggle itself round-trips through the mix builder.
        Player *player = m_context->backend.player();
        player->setEqualizer(false, 12.0, gains);
        QVERIFY(!player->eqEnabled());
        player->setEqualizer(true, 12.0, gains);
        QVERIFY(player->eqEnabled());
        player->setEqualizer(false, 0.0, {});
    }

    void diagnosticsSnapshotShape()
    {
        // Always-on reporter: snapshot carries operational facts only —
        // no history/library contents beyond aggregate counts.
        DiagnosticsReporter *reporter = m_context->backend.diagnostics();
        QVERIFY(reporter != nullptr);
        const QJsonObject snapshot = reporter->collectSnapshot();
        QVERIFY(snapshot.contains(QStringLiteral("appVersion")));
        QVERIFY(snapshot.contains(QStringLiteral("qtVersion")));
        QVERIFY(snapshot.contains(QStringLiteral("os")));
        QVERIFY(!snapshot.value(QStringLiteral("installId")).toString().isEmpty());
        QVERIFY(snapshot.contains(QStringLiteral("crashedLastSession")));
        QVERIFY(snapshot.contains(QStringLiteral("counts")));
        QVERIFY(snapshot.contains(QStringLiteral("logTail")));
        QVERIFY(!snapshot.contains(QStringLiteral("history")));
        QVERIFY(!snapshot.contains(QStringLiteral("tracks")));
        QVERIFY(!snapshot.value(QStringLiteral("logTail"))
                     .toString()
                     .contains(QDir::homePath()));
    }

    void ttsEngineBecomesReady()
    {
#ifdef MOODIFY_TTS
        if (QTextToSpeech::availableEngines().isEmpty())
            QSKIP("no speech engines installed");
        QTextToSpeech speech;
        QTRY_VERIFY_WITH_TIMEOUT(speech.state() == QTextToSpeech::Ready, 8000);
        QVERIFY(!speech.availableVoices().isEmpty());
#else
        QSKIP("built without MOODIFY_TTS (Qt TextToSpeech not found at configure time)");
#endif
    }

    void playerBarExposesAccessibleNames()
    {
        PlayerBar bar(*m_context);
        bar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bar));

        int named = 0;
        bool foundVideoToggle = false;
        bool foundPlayPause = false;
        for (QToolButton *button : bar.findChildren<QToolButton *>()) {
            if (!button->accessibleName().isEmpty())
                ++named;
            if (button->accessibleName() == QStringLiteral("Music video"))
                foundVideoToggle = true;
        }
        for (QPushButton *button : bar.findChildren<QPushButton *>()) {
            if (button->accessibleName() == QStringLiteral("Play or pause"))
                foundPlayPause = true;
        }
        QVERIFY2(named >= 5, "player bar buttons should carry accessible names");
        // Playback is audio-only from the bar: no button may switch the
        // stream to a music video.
        QVERIFY(!foundVideoToggle);
        QVERIFY(foundPlayPause);
    }
};

QTEST_MAIN(TestAccessibility)
#include "tst_accessibility.moc"
