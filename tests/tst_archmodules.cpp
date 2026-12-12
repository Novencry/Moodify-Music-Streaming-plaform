#include <QtTest>

#ifdef MOODIFY_ARCH_MODULES
#include "ArchModuleManager.h"
#include "Track.h"
#include "YtDlp.h"
#include "ZipArchive.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QNetworkAccessManager>
#include <QTemporaryDir>
#include <QUrl>

namespace {

// Android-style module script (async fetch + (song, context) args +
// settings from the manifest). Written line-by-line with ordinary
// strings: multi-line raw JS strings desync moc's lexer in this file.
QByteArray androidStyleScript()
{
    // Promise-chain style (no async/await syntax): same Android
    // signatures and fetch() usage, maximally portable across JS engines.
    const QStringList lines = {
        QStringLiteral("module.exports = {"),
        QStringLiteral("  searchTracks: function(query, limit, context) {"),
        QStringLiteral("    if (!context.settings.apiToken || context.settings.apiToken.value !== 'dev-token') return [];"),
        QStringLiteral("    return [{ id: 'prov-9', title: 'Android Song', artists: ['Android Artist'], album: 'Android Album', duration: 200 }];"),
        QStringLiteral("  },"),
        QStringLiteral("  getTrackStreamUrl: function(trackId, quality, context) {"),
        QStringLiteral("    return trackId === 'prov-9' ? { url: 'https://example.test/android.m4a', mimeType: 'audio/mp4' } : null;"),
        QStringLiteral("  },"),
        QStringLiteral("  getLyrics: function(song, context) {"),
        QStringLiteral("    return fetch('https://127.0.0.1:9/lyrics')"),
        QStringLiteral("      .catch(function(e) { return null; })"),
        QStringLiteral("      .then(function() { return { format: 'lrc', lyrics: '[00:01.00]android style works for ' + song.title }; });"),
        QStringLiteral("  }"),
        QStringLiteral("};"),
    };
    return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

// Android .arch manifest.json for the script above.
QByteArray androidStyleManifest(const QByteArray &script, bool goodSha)
{
    const QString sha = goodSha
        ? QString::fromLatin1(QCryptographicHash::hash(script, QCryptographicHash::Sha256).toHex())
        : QStringLiteral("0000000000000000000000000000000000000000000000000000000000000000");
    const QJsonObject settings{
        {QStringLiteral("apiToken"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("password")},
                     {QStringLiteral("label"), QStringLiteral("Token")},
                     {QStringLiteral("defaultValue"), QStringLiteral("dev-token")},
                     {QStringLiteral("secret"), true}}}};
    const QJsonObject module{
        {QStringLiteral("id"), QStringLiteral("android-style")},
        {QStringLiteral("name"), QStringLiteral("Android Style")},
        {QStringLiteral("version"), QStringLiteral("2.0")},
        {QStringLiteral("author"), QStringLiteral("test")},
        {QStringLiteral("capabilities"),
         QJsonArray{QStringLiteral("searchTracks"), QStringLiteral("getTrackStreamUrl"),
                    QStringLiteral("getLyrics")}},
        {QStringLiteral("settings"), settings}};
    const QJsonObject root{{QStringLiteral("format"), QStringLiteral("moodify.module")},
                           {QStringLiteral("formatVersion"), 1},
                           {QStringLiteral("apiVersion"), 1},
                           {QStringLiteral("entry"), QStringLiteral("provider.js")},
                           {QStringLiteral("sha256"), sha},
                           {QStringLiteral("module"), module}};
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

} // namespace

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

    // Android .arch source compatibility: folder package with the
    // Android manifest shape (sha256 verified, settings defaults
    // plumbed into context.settings) and an async fetch()-based
    // provider.js answering through the PC manager's synchronously
    // shaped calls (promises settled by the manager's pump).
    void androidStyleModuleLoadsAndAnswers()
    {
        const QString dir = ArchModuleManager::modulesDir() + QStringLiteral("/android-style");
        QVERIFY(QDir().mkpath(dir));
        const QByteArray script = androidStyleScript();
        QVERIFY(writeFile(dir + QStringLiteral("/provider.js"), script));
        QVERIFY(writeFile(dir + QStringLiteral("/manifest.json"), androidStyleManifest(script, true)));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QCOMPARE(manager.modules().size(), 1);
        QVERIFY2(manager.modules().first().loaded,
                 qPrintable(manager.modules().first().loadError));
        QCOMPARE(manager.modules().first().name, QStringLiteral("Android Style"));

        Track track;
        track.title = QStringLiteral("Android Song");
        track.artist = QStringLiteral("Android Artist");
        QString lyrics;
        QString provider;
        QVERIFY(manager.getLyrics(track, lyrics, provider));
        QCOMPARE(lyrics, QStringLiteral("[00:01.00]android style works for Android Song"));

        const QVector<Track> found = manager.searchTracks(QStringLiteral("android"));
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().title, QStringLiteral("Android Song"));
        QCOMPARE(found.first().artist, QStringLiteral("Android Artist"));
        QCOMPARE(found.first().durationSec, 200);
        QCOMPARE(manager.getTrackStreamUrl(found.first()),
                 QStringLiteral("https://example.test/android.m4a"));

        QVERIFY(QDir(dir).removeRecursively());
    }

    void androidStyleBadShaIsRejected()
    {
        const QString dir = ArchModuleManager::modulesDir() + QStringLiteral("/android-badsha");
        QVERIFY(QDir().mkpath(dir));
        const QByteArray script = androidStyleScript();
        QVERIFY(writeFile(dir + QStringLiteral("/provider.js"), script));
        QVERIFY(writeFile(dir + QStringLiteral("/manifest.json"), androidStyleManifest(script, false)));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QCOMPARE(manager.modules().size(), 1);
        QVERIFY(!manager.modules().first().loaded);
        QVERIFY(manager.modules().first().loadError.contains(QStringLiteral("SHA-256")));

        QVERIFY(QDir(dir).removeRecursively());
    }

    // A real .arch ZIP (stored entries) imports through
    // importModuleFile's unpack path and loads as the same module.
    void androidArchZipImports()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("powershell")).isEmpty())
            QSKIP("powershell not available for Expand-Archive");

        const QByteArray script = androidStyleScript();
        QByteArray zip;
        QString error;
        QVector<ZipEntry> entries;
        entries.append({QStringLiteral("manifest.json"), androidStyleManifest(script, true)});
        entries.append({QStringLiteral("provider.js"), script});
        QVERIFY(writeStoredZip(entries, &zip, &error));
        const QString zipPath = QDir::tempPath() + QStringLiteral("/moodify-android-style-test.arch");
        QVERIFY(writeFile(zipPath, zip));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QString importError;
        QVERIFY2(manager.importModuleFile(zipPath, &importError), qPrintable(importError));
        QCOMPARE(manager.modules().size(), 1);
        QVERIFY2(manager.modules().first().loaded,
                 qPrintable(manager.modules().first().loadError));

        Track track;
        track.title = QStringLiteral("Android Song");
        QString lyrics;
        QString provider;
        QVERIFY(manager.getLyrics(track, lyrics, provider));
        QCOMPARE(lyrics, QStringLiteral("[00:01.00]android style works for Android Song"));

        QFile::remove(zipPath);
        // importModuleFile unpacks to modulesDir/<zip basename>.
        QVERIFY(QDir(ArchModuleManager::modulesDir()
                         + QStringLiteral("/moodify-android-style-test"))
                    .removeRecursively());
    }

    // Real-world package probe (opt-in): point
    // MOODIFY_TEST_ARCH_PACKAGE at a genuine Android .arch file to
    // verify import + load + (optionally, via
    // MOODIFY_TEST_ARCH_LYRICS="Artist|Title") a live getLyrics call
    // through that exact package. Skipped in CI without the env var.
    void externalAndroidPackageLoads()
    {
        const QString packagePath = qEnvironmentVariable("MOODIFY_TEST_ARCH_PACKAGE");
        if (packagePath.isEmpty())
            QSKIP("set MOODIFY_TEST_ARCH_PACKAGE to a .arch file to run");
        QVERIFY(QFileInfo::exists(packagePath));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QString importError;
        QVERIFY2(manager.importModuleFile(packagePath, &importError), qPrintable(importError));
        QVERIFY(!manager.modules().isEmpty());
        bool anyLoaded = false;
        for (const auto &module : manager.modules())
            anyLoaded = anyLoaded || module.loaded;
        QVERIFY2(anyLoaded, "no module from the package loaded");

        const QString lyricsSpec = qEnvironmentVariable("MOODIFY_TEST_ARCH_LYRICS");
        if (!lyricsSpec.isEmpty()) {
            const QStringList parts = lyricsSpec.split(QLatin1Char('|'));
            QCOMPARE(parts.size(), 2);
            Track track;
            track.artist = parts.at(0);
            track.title = parts.at(1);
            QString lyrics;
            QString provider;
            QVERIFY2(manager.getLyrics(track, lyrics, provider),
                     "module returned no lyrics for the requested song");
            QVERIFY(!lyrics.trimmed().isEmpty());
        }

        // Clean up the imported folder so later tests stay deterministic.
        const QString folder = ArchModuleManager::modulesDir() + QLatin1Char('/')
            + QFileInfo(packagePath).completeBaseName();
        QDir(folder).removeRecursively();
    }

    void bridgeRejectsFileScheme()
    {
        const QString dir = ArchModuleManager::modulesDir() + QStringLiteral("/bridge-file-scheme");
        QVERIFY(QDir().mkpath(dir));
        const QString secretPath = QDir::tempPath() + QStringLiteral("/moodify-bridge-secret.txt");
        QVERIFY(writeFile(secretPath, QByteArrayLiteral("local secret")));
        const QString fileUrl = QUrl::fromLocalFile(secretPath).toString();
        QVERIFY(writeFile(dir + QStringLiteral("/manifest.json"),
                          QByteArrayLiteral("{\"id\":\"bridge-file-scheme\",\"name\":\"Bridge\",\"version\":\"1.0\"}")));
        const QString script = QStringLiteral("module.exports={getLyrics:function(t){var r=httpGet(")
            + QString::fromUtf8(QJsonDocument(QJsonArray{fileUrl})
                                    .toJson(QJsonDocument::Compact).mid(1).chopped(1))
            + QStringLiteral(");return r.ok?('LEAK:'+r.body):('blocked:'+r.status+':'+r.error);}};");
        QVERIFY(writeFile(dir + QStringLiteral("/index.js"), script.toUtf8()));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QCOMPARE(manager.modules().size(), 1);
        QVERIFY2(manager.modules().first().loaded, qPrintable(manager.modules().first().loadError));

        Track track;
        track.title = QStringLiteral("x");
        QString lyrics;
        QString provider;
        QVERIFY(manager.getLyrics(track, lyrics, provider));
        QVERIFY2(lyrics.startsWith(QStringLiteral("blocked:0:")), qPrintable(lyrics));
        QVERIFY(!lyrics.contains(QStringLiteral("local secret")));

        QFile::remove(secretPath);
        QVERIFY(QDir(dir).removeRecursively());
    }

    void manifestEntryTraversalIsRejected()
    {
        const QString dir = ArchModuleManager::modulesDir() + QStringLiteral("/traversal-entry");
        QVERIFY(QDir().mkpath(dir));
        const QString outside = QFileInfo(ArchModuleManager::modulesDir()).absolutePath()
            + QStringLiteral("/moodify-escape.js");
        QVERIFY(writeFile(outside, QByteArrayLiteral("module.exports={};")));
        QVERIFY(writeFile(dir + QStringLiteral("/manifest.json"),
                          QByteArrayLiteral("{\"id\":\"traversal-entry\",\"main\":\"../../moodify-escape.js\"}")));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QCOMPARE(manager.modules().size(), 1);
        QVERIFY(!manager.modules().first().loaded);
        QVERIFY(manager.modules().first().loadError.contains(QStringLiteral("not allowed")));

        QFile::remove(outside);
        QVERIFY(QDir(dir).removeRecursively());
    }

    void archFileWithEmptyBaseNameDoesNotWipeModulesDir()
    {
        const QString modulesDir = ArchModuleManager::modulesDir();
        const QString keeper = modulesDir + QStringLiteral("/keeper-module");
        QVERIFY(QDir().mkpath(keeper));
        QVERIFY(writeFile(keeper + QStringLiteral("/marker.txt"), QByteArrayLiteral("keep")));
        QTemporaryDir source;
        QVERIFY(source.isValid());
        const QString archPath = source.path() + QStringLiteral("/.arch");
        QVERIFY(writeFile(archPath, QByteArrayLiteral("PK")));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QString error;
        QVERIFY(!manager.importModuleFile(archPath, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(QFile::exists(keeper + QStringLiteral("/marker.txt")));

        QVERIFY(QDir(keeper).removeRecursively());
    }

    void brokenArchKeepsTheInstalledModuleOfThatName()
    {
        const QString installed = ArchModuleManager::modulesDir() + QStringLiteral("/replace-me");
        QVERIFY(QDir().mkpath(installed));
        QVERIFY(writeFile(installed + QStringLiteral("/marker.txt"), QByteArrayLiteral("keep")));
        QTemporaryDir source;
        QVERIFY(source.isValid());
        const QString archPath = source.path() + QStringLiteral("/replace-me.arch");
        QVERIFY(writeFile(archPath, QByteArrayLiteral("PK not a real zip")));

        QNetworkAccessManager net;
        ArchModuleManager manager(&net);
        QString error;
        QVERIFY(!manager.importModuleFile(archPath, &error));
        QVERIFY(QFile::exists(installed + QStringLiteral("/marker.txt")));

        QVERIFY(QDir(installed).removeRecursively());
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
