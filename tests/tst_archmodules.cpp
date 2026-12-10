#include <QtTest>

#ifdef MOODIFY_ARCH_MODULES
#include "ArchModuleManager.h"
#include "Track.h"
#include "YtDlp.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QNetworkAccessManager>

using namespace moodify;

class TestArchModules : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        // The test-mode modules dir persists across runs on this
        // machine: start from a clean slate so module counts are exact.
        QDir(ArchModuleManager::modulesDir()).removeRecursively();
        QVERIFY(QDir().mkpath(ArchModuleManager::modulesDir()));
    }

    // A JS module placed in the modules dir loads, advertises its
    // getLyrics capability, and answers through the manager — the
    // Backend/LyricsClient wiring path end to end (no network: the
    // module returns a fixed string).
    void jsModuleLoadsAndAnswersLyrics()
    {
        const QString dir = ArchModuleManager::modulesDir();
        QVERIFY(QDir().mkpath(dir + QStringLiteral("/smoke-module")));
        const QString manifest = dir + QStringLiteral("/smoke-module/manifest.json");
        const QString script = dir + QStringLiteral("/smoke-module/index.js");
        {
            QFile mf(manifest);
            QVERIFY(mf.open(QIODevice::WriteOnly));
            mf.write(R"({"id":"smoke-module","name":"Smoke Module","version":"1.0","author":"test"})");
        }
        {
            QFile sf(script);
            QVERIFY(sf.open(QIODevice::WriteOnly));
            sf.write(R"JS(
module.exports = {
    getLyrics: function(track) {
        return "[00:01.00]arch lyrics for " + (track.title || "");
    }
};
)JS");
        }

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        const auto modules = manager.modules();
        QCOMPARE(modules.size(), 1);
        QVERIFY(modules.first().loaded);
        QVERIFY(modules.first().capabilities.contains(QStringLiteral("getLyrics")));

        Track track;
        track.title = QStringLiteral("Smoke Song");
        track.artist = QStringLiteral("Smoke Artist");
        QString lyrics;
        QString provider;
        QVERIFY(manager.getLyrics(track, lyrics, provider));
        QCOMPARE(lyrics, QStringLiteral("[00:01.00]arch lyrics for Smoke Song"));
        QCOMPARE(provider, QStringLiteral("Smoke Module"));

        QVERIFY(QDir(dir + QStringLiteral("/smoke-module")).removeRecursively());
    }

    // Playback chain: an .arch provider's searchTracks +
    // getTrackStreamUrl answer before yt-dlp is consulted, surfacing
    // as YtDlp::streamReady (Android provider-chain parity).
    void archStreamResolvesThroughModule()
    {
        if (YtDlp::executable().isEmpty())
            QSKIP("yt-dlp not available, fetchAudio would fail before the arch attempt");

        const QString dir = ArchModuleManager::modulesDir();
        QVERIFY(QDir().mkpath(dir + QStringLiteral("/smoke-stream-module")));
        {
            QFile mf(dir + QStringLiteral("/smoke-stream-module/manifest.json"));
            QVERIFY(mf.open(QIODevice::WriteOnly));
            mf.write("{\"id\":\"smoke-stream-module\",\"name\":\"Stream Module\",\"version\":\"1.0\"}");
        }
        {
            QFile sf(dir + QStringLiteral("/smoke-stream-module/index.js"));
            QVERIFY(sf.open(QIODevice::WriteOnly));
            // One-line JS (single quotes): multi-line raw strings here
            // desync moc's lexer (parse error at the closing brace).
            sf.write("module.exports={searchTracks:function(q){return [{id:'prov-1',title:'Arch Song',"
                     "artist:'Arch Artist',durationSec:200}];},getTrackStreamUrl:function(t){"
                     "return t.id==='prov-1'?'https://example.test/arch-stream.m4a':'';}};");
        }

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QVERIFY2(manager.modules().size() == 1 && manager.modules().first().loaded,
                 qPrintable(manager.modules().isEmpty()
                                ? QStringLiteral("no modules loaded")
                                : manager.modules().first().loadError));
        YtDlp ytdlp;
        ytdlp.setArchModuleManager(&manager);
        // Lambda capture instead of QSignalSpy: the emit is synchronous
        // inside fetchAudioStreamFirst, and the spy missed it in this
        // harness (Track-arg signals from a stack YtDlp). The lambda
        // verifies the same contract: exactly one streamReady, right URL.
        int streamCount = 0;
        QString streamUrl;
        connect(&ytdlp, &YtDlp::streamReady, &ytdlp,
                [&streamCount, &streamUrl](const Track &, const QString &url) {
                    ++streamCount;
                    streamUrl = url;
                });
        QSignalSpy failSpy(&ytdlp, &YtDlp::audioFailed);

        Track track;
        track.source = TrackSource::YouTube;
        track.id = QStringLiteral("archSmokeUncached1");
        track.title = QStringLiteral("Arch Song");
        track.artist = QStringLiteral("Arch Artist");
        ytdlp.fetchAudioStreamFirst(track);

        for (int i = 0; i < 50 && streamCount == 0; ++i)
            QTest::qWait(100);
        QCOMPARE(streamCount, 1);
        QCOMPARE(streamUrl, QStringLiteral("https://example.test/arch-stream.m4a"));
        QCOMPARE(failSpy.count(), 0);

        QVERIFY(QDir(dir + QStringLiteral("/smoke-stream-module")).removeRecursively());
    }

    void missingModuleDirIsNotFatal()
    {
        // reloadModules() on an empty/nonexistent dir yields zero
        // modules, not a crash (fresh install path).
        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QCOMPARE(manager.modules().size(), 0);
    }
};

#else
// Arch modules disabled at configure time (Qt Qml unavailable): the
// suite still builds and passes vacuously so ctest stays green.
class TestArchModules : public QObject
{
    Q_OBJECT
private slots:
    void archModulesDisabled() { QVERIFY(true); }
};
#endif

QTEST_GUILESS_MAIN(TestArchModules)
#include "tst_archmodules.moc"
