#include "ArchModuleManager.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>



namespace moodify {
namespace {



class ArchNetBridge : public QObject {
    Q_OBJECT
public:
    explicit ArchNetBridge(QNetworkAccessManager *net, QObject *parent = nullptr)
        : QObject(parent), m_net(net) {}

    Q_INVOKABLE QVariantMap request(const QString &method, const QString &url,
                                    const QVariantMap &headers = {},
                                    const QString &body = {}) {
        QVariantMap res;
        const QUrl target(url);
        const QString scheme = target.scheme().toLower();
        const bool allowedScheme =
            scheme == QLatin1String("http") || scheme == QLatin1String("https");
        if (!m_net || url.isEmpty() || !target.isValid() || !allowedScheme) {
            res["ok"] = false;
            res["status"] = 0;
            res["body"] = QString();
            if (!url.isEmpty() && !allowedScheme)
                res["error"] = QStringLiteral("Only http and https URLs are allowed");
            return res;
        }

        QNetworkRequest req{target};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("MusicPlayer-ArchRuntime/1.0"));
        for (auto it = headers.constBegin(); it != headers.constEnd(); ++it)
            req.setRawHeader(it.key().toUtf8(), it.value().toString().toUtf8());

        QNetworkReply *reply = nullptr;
        const QString m = method.trimmed().toUpper();
        if (m == QStringLiteral("POST"))
            reply = m_net->post(req, body.toUtf8());
        else
            reply = m_net->get(req);

        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        connect(&timer, &QTimer::timeout, &loop, [&]() {
            reply->abort();
            loop.quit();
        });
        timer.start(15000);
        loop.exec();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = reply->readAll();
        res["ok"] = (reply->error() == QNetworkReply::NoError);
        res["status"] = status;
        res["body"] = QString::fromUtf8(raw);
        reply->deleteLater();
        return res;
    }

    Q_INVOKABLE void log(const QString &msg) {
        qDebug() << "[arch-module]" << msg;
    }

private:
    QNetworkAccessManager *m_net = nullptr;
};

const char kCommonJsBootstrap[] = R"JS(
var module = { exports: {} };
var exports = module.exports;
var console = {
  log: function() { __archNet.log(Array.prototype.slice.call(arguments).join(' ')); },
  warn: function() { __archNet.log('WARN: ' + Array.prototype.slice.call(arguments).join(' ')); },
  error: function() { __archNet.log('ERR: ' + Array.prototype.slice.call(arguments).join(' ')); }
};
function httpGet(url, headers) {
  return __archNet.request('GET', url, headers || {}, '');
}
function httpPost(url, body, headers) {
  var payload = (typeof body === 'string') ? body : JSON.stringify(body || {});
  return __archNet.request('POST', url, headers || {'Content-Type': 'application/json'}, payload);
}
function fetchJson(url, options) {
  var opts = options || {};
  var r = __archNet.request(opts.method || 'GET', url, opts.headers || {}, opts.body || '');
  try { return JSON.parse(r.body); } catch (e) { return null; }
}
// Android .arch API: global fetch() returning a Promise of a
// Response-like object, bridged onto the synchronous __archNet.
// Bodies are buffered by the bridge, so text()/json() resolve
// immediately with the already-downloaded payload.
var __archSettingsForSearch = {};
if (typeof fetch === 'undefined') {
  var fetch = function(url, options) {
    var opts = options || {};
    var headers = {};
    var h = opts.headers;
    if (h) {
      if (typeof h.forEach === 'function') h.forEach(function(v, k) { headers[k] = v; });
      else if (Array.isArray(h)) h.forEach(function(p) { headers[p[0]] = p[1]; });
      else headers = h;
    }
    var body = '';
    if (opts.body != null) body = (typeof opts.body === 'string') ? opts.body : String(opts.body);
    var r = __archNet.request(String(opts.method || 'GET').toUpperCase(), String(url), headers, body);
    if (r && r.error) return Promise.reject(new Error(String(r.error)));
    if (r && !r.ok && !r.status) return Promise.reject(new Error('Network request failed'));
    var bodyText = (r && r.body) || '';
    var hdrs = (r && r.headers) || {};
    return Promise.resolve({
      ok: !!(r && r.ok),
      status: (r && r.status) || 0,
      headers: {
        get: function(n) {
          var want = String(n).toLowerCase();
          for (var k in hdrs) if (k.toLowerCase() === want) return hdrs[k];
          return null;
        },
        forEach: function(cb) { for (var k in hdrs) cb(hdrs[k], k); }
      },
      text: function() { return Promise.resolve(bodyText); },
      json: function() { return Promise.resolve(JSON.parse(bodyText)); }
    });
  };
}
)JS";

// Known limitation (verified on Qt 6.8): QJSEngine's parser rejects
// `async` method shorthand / await syntax with a SyntaxError, so
// Android modules written with async/await fail to load on PC (shown
// as a load error in Settings) while promise-chain modules work.
// Android's QuickJS accepts both styles.
//
// Android .arch compatibility wrapper, evaluated after the module
// script: adapts Android signatures ((song, context), (trackId,
// quality, context), Promise returns, {artists:[...]} shapes) to the
// PC manager's single-map synchronous calls, and normalizes results
// back. Modules written in the PC-native style (1-arg functions)
// keep working: dispatch is by declared parameter count.
const char kAndroidCompatBootstrap[] = R"JS(
(function() {
  var ex = module.exports;
  function settingsFrom(arg) {
    var out = {};
    var s = (arg && arg.__archSettings) || __archSettingsForSearch || {};
    for (var k in s) out[k] = { value: s[k] };
    return out;
  }
  function songFrom(map) {
    map = map || {};
    var artist = map.artist || '';
    var durMs = (map.durationSec || 0) * 1000;
    return {
      id: map.id || null, title: map.title || '', artist: artist,
      artists: artist ? [artist] : [], album: map.album || null,
      albumId: map.albumId || null, duration: durMs, durationMs: durMs,
      durationSec: map.durationSec || 0,
      artworkUrl: map.artworkUrl || null, thumbnailUrl: map.artworkUrl || null,
      query: ((artist + ' - ' + (map.title || '')).trim()),
      explicit: null, year: null, trackNumber: null, discNumber: null
    };
  }
  function ctxFor(map) {
    var s = songFrom(map);
    return { settings: settingsFrom(map), song: s, track: s, metadata: s, item: s };
  }
  function chan(r, norm) {
    if (r && typeof r.then === 'function') return r.then(function(v) { return norm(v); });
    return norm(r);
  }
  function textOf(a) { return (a && typeof a === 'object') ? (a.name || '') : String(a == null ? '' : a); }
  function normLyrics(r) {
    if (typeof r === 'string') return r;
    if (Array.isArray(r)) {
      for (var i = 0; i < r.length; i++) { var n = normLyrics(r[i]); if (n) return n; }
      return '';
    }
    if (r && typeof r === 'object') {
      if (typeof r.lyrics === 'string') return r.lyrics;
      if (typeof r.text === 'string') return r.text;
    }
    return '';
  }
  function normTracks(r) {
    if (!r || typeof r !== 'object') return [];
    var arr = Array.isArray(r) ? r : (r.tracks || r.items || []);
    var out = [];
    for (var i = 0; i < arr.length; i++) {
      var t = arr[i];
      if (!t) continue;
      var artists = t.artists || (t.artist ? [t.artist] : []);
      var artistStr = Array.isArray(artists) ? artists.map(textOf).join(', ') : String(artists);
      var durSec = t.durationSec || Math.round((t.durationMs || ((t.duration || 0) * 1000)) / 1000);
      out.push({
        id: t.id || '', title: t.title || t.name || '', artist: artistStr,
        album: (t.album && typeof t.album === 'object') ? (t.album.title || t.album.name || '') : (t.album || ''),
        albumId: t.albumId || '', durationSec: durSec,
        artworkUrl: t.artworkUrl || t.thumbnailUrl || ''
      });
    }
    return out;
  }
  function normStream(r) {
    if (typeof r === 'string') return r;
    if (r && typeof r === 'object') return { url: r.url || r.streamUrl || '' };
    return '';
  }
  function normMeta(r) {
    if (!r || typeof r !== 'object') return {};
    var out = {};
    if (r.title) out.title = r.title;
    if (r.album) out.album = (typeof r.album === 'object') ? (r.album.title || r.album.name || '') : r.album;
    var artistStr = '';
    if (Array.isArray(r.artists)) artistStr = r.artists.map(textOf).join(', ');
    else if (r.artist) artistStr = String(r.artist);
    if (artistStr) out.artist = artistStr;
    if (r.artworkUrl) out.artworkUrl = r.artworkUrl;
    if (r.thumbnailUrl) out.artworkUrl = r.thumbnailUrl;
    return out;
  }
  function normCanvas(r) {
    if (typeof r === 'string') return r;
    if (r && typeof r === 'object') {
      return { url: r.videoUrl || r.videoUrlVertical || r.animated || r.animatedVertical || r.staticImage || r.url || '' };
    }
    return '';
  }
  var norms = {
    getLyrics: normLyrics, searchTracks: normTracks, getTrackStreamUrl: normStream,
    getTrackMetadata: normMeta, getCanvas: normCanvas
  };
  for (var name in norms) {
    (function(name) {
      var orig = ex[name];
      if (typeof orig !== 'function') return;
      var androidStyle = orig.length >= 2;
      ex[name] = function(arg) {
        var r;
        if (!androidStyle) {
          r = orig(arg);
        } else if (name === 'searchTracks') {
          r = orig(arg, 10, { settings: settingsFrom(arg), song: null });
        } else if (name === 'getTrackStreamUrl') {
          r = orig(arg && arg.id, undefined, ctxFor(arg));
        } else {
          r = orig(songFrom(arg), ctxFor(arg));
        }
        return chan(r, norms[name]);
      };
    })(name);
  }
})();
)JS";

const char *const kKnownCapabilities[] = {
    "searchTracks", "getTrackMetadata", "getAlbum", "getLyrics", "getCanvas", "getTrackStreamUrl",
    "getHiResStreamUrl"
};

struct CallGuard {
    explicit CallGuard(int &counter) : m_counter(counter) { ++m_counter; }
    ~CallGuard() { --m_counter; }
    CallGuard(const CallGuard &) = delete;
    CallGuard &operator=(const CallGuard &) = delete;
    int &m_counter;
};

bool isSafeRelativeEntry(const QString &rel)
{
    QString normalized = rel;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (normalized.isEmpty() || normalized.startsWith(QLatin1Char('/'))
        || normalized.contains(QLatin1Char(':')) || QDir::isAbsolutePath(normalized))
        return false;
    const QStringList parts = normalized.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        if (part == QLatin1String(".."))
            return false;
    }
    return true;
}

QString safeArchDirName(const QString &baseName)
{
    QString out;
    for (const QChar ch : baseName) {
        out += (ch.isLetterOrNumber() || ch == QLatin1Char('-') || ch == QLatin1Char('_')
                || ch == QLatin1Char('.'))
                   ? ch
                   : QLatin1Char('_');
    }
    int begin = 0;
    int end = out.size();
    while (begin < end && out.at(begin) == QLatin1Char('.'))
        ++begin;
    while (end > begin && out.at(end - 1) == QLatin1Char('.'))
        --end;
    return out.mid(begin, end - begin);
}

bool extractZipToDirectory(const QString &zipPath, const QString &destDir)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("MOODIFY_ARCH_SRC"), QDir::toNativeSeparators(zipPath));
    env.insert(QStringLiteral("MOODIFY_ARCH_DST"), QDir::toNativeSeparators(destDir));
    QProcess proc;
    proc.setProcessEnvironment(env);
    // ZipFile (not Expand-Archive): the .arch extension is rejected by
    // Expand-Archive despite ZIP content.
    proc.start(QStringLiteral("powershell"),
               {QStringLiteral("-NoProfile"), QStringLiteral("-Command"),
                QStringLiteral("Add-Type -AssemblyName System.IO.Compression.FileSystem; "
                               "[System.IO.Compression.ZipFile]::ExtractToDirectory("
                               "$env:MOODIFY_ARCH_SRC, $env:MOODIFY_ARCH_DST)")});
    if (!proc.waitForFinished(15000)) {
        proc.kill();
        proc.waitForFinished(2000);
        return false;
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

}

ArchModuleManager::ArchModuleManager(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_net(network) {
    QDir().mkpath(modulesDir());
    reloadModules();
}

ArchModuleManager::~ArchModuleManager() {
    clearLoaded();
}

QString ArchModuleManager::modulesDir() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return base + QStringLiteral("/modules");
}

bool ArchModuleManager::clearLoaded() {
    if (m_inFlight > 0)
        return false;
    for (LoadedModule &m : m_loaded) {
        if (m.engine) {
            m.engine->deleteLater();
            m.engine = nullptr;
        }
    }
    m_loaded.clear();
    m_modules.clear();
    return true;
}

bool ArchModuleManager::reloadModules() {
    if (!clearLoaded())
        return false;

    QDir dir(modulesDir());
    if (!dir.exists())
        dir.mkpath(QStringLiteral("."));

    const QFileInfoList entries =
        dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &fi : entries) {
        if (fi.isFile() && !fi.suffix().compare(QStringLiteral("js"), Qt::CaseInsensitive) == 0
            && !fi.suffix().compare(QStringLiteral("arch"), Qt::CaseInsensitive) == 0) {
            continue;
        }
        LoadedModule mod;
        loadSingleModule(fi.absoluteFilePath(), mod);
        m_modules.push_back(mod.info);
        m_loaded.push_back(mod);
    }

    emit modulesChanged();
    return true;
}

bool ArchModuleManager::loadSingleModule(const QString &dirOrFile, LoadedModule &out) {
    QFileInfo fi(dirOrFile);
    QString entryJs;
    QString manifestPath;
    QString androidSha256;

    // Android .arch package dropped directly into the modules dir:
    // unpack outside the scan dir (avoid duplicate registration with
    // the folder import path) and load the folder.
    if (!fi.isDir() && fi.suffix().compare(QStringLiteral("arch"), Qt::CaseInsensitive) == 0) {
        const QString dirName = safeArchDirName(fi.completeBaseName());
        if (dirName.isEmpty()) {
            out.info.id = fi.fileName();
            out.info.name = out.info.id;
            out.info.filePath = dirOrFile;
            out.info.loadError = tr("Invalid .arch file name.");
            return false;
        }
        const QString unpackDir = QDir::tempPath() + QStringLiteral("/moodify-arch/") + dirName;
        QDir(unpackDir).removeRecursively();
        QDir().mkpath(unpackDir);
        if (!extractZipToDirectory(fi.absoluteFilePath(), unpackDir)) {
            out.info.id = fi.completeBaseName();
            out.info.name = out.info.id;
            out.info.filePath = dirOrFile;
            out.info.loadError = tr("Failed to unpack .arch archive.");
            return false;
        }
        return loadSingleModule(unpackDir, out);
    }

    if (fi.isDir()) {
        manifestPath = fi.absoluteFilePath() + QStringLiteral("/manifest.json");
        entryJs = fi.absoluteFilePath() + QStringLiteral("/index.js");
        if (!QFileInfo::exists(entryJs)) {
            const QStringList jsFiles =
                QDir(dirOrFile).entryList({QStringLiteral("*.js")}, QDir::Files);
            if (!jsFiles.isEmpty())
                entryJs = fi.absoluteFilePath() + QLatin1Char('/') + jsFiles.first();
        }
        out.info.id = fi.fileName();
    } else {
        entryJs = fi.absoluteFilePath();
        out.info.id = fi.completeBaseName();
    }

    out.info.name = out.info.id;
    out.info.version = QStringLiteral("1.0");
    out.info.filePath = dirOrFile;

    if (!manifestPath.isEmpty() && QFileInfo::exists(manifestPath)) {
        QFile mf(manifestPath);
        if (mf.open(QIODevice::ReadOnly)) {
            const QJsonObject obj = QJsonDocument::fromJson(mf.readAll()).object();
            const QJsonObject androidModule = obj.value(QStringLiteral("module")).toObject();
            const bool androidManifest =
                !androidModule.isEmpty()
                && obj.value(QStringLiteral("format")).toString() == QStringLiteral("moodify.module");
            if (androidManifest) {
                // Android .arch manifest: identity lives under "module",
                // entry script is obj.entry ("provider.js"), sha256 of
                // the exact script bytes is verified below.
                if (!androidModule.value(QStringLiteral("id")).toString().isEmpty())
                    out.info.id = androidModule.value(QStringLiteral("id")).toString();
                QString displayName = androidModule.value(QStringLiteral("displayName")).toString();
                if (displayName.isEmpty())
                    displayName = androidModule.value(QStringLiteral("name")).toString();
                if (!displayName.isEmpty())
                    out.info.name = displayName;
                if (!androidModule.value(QStringLiteral("version")).toString().isEmpty())
                    out.info.version = androidModule.value(QStringLiteral("version")).toString();
                out.info.author = androidModule.value(QStringLiteral("author")).toString();
                out.info.description = androidModule.value(QStringLiteral("description")).toString();
                const QString entry = obj.value(QStringLiteral("entry")).toString();
                if (!entry.isEmpty()) {
                    if (!isSafeRelativeEntry(entry)) {
                        out.info.loadError = tr("Manifest entry path is not allowed.");
                        return false;
                    }
                    entryJs = fi.absoluteFilePath() + QLatin1Char('/') + entry;
                }
                androidSha256 = obj.value(QStringLiteral("sha256")).toString().trimmed().toLower();
                // Settings defaults (object-map or array declarations);
                // QSettings overrides win when present.
                const QJsonValue settingsValue = androidModule.value(QStringLiteral("settings"));
                const auto applyDecl = [&](const QString &key, const QJsonValue &decl) {
                    if (key.isEmpty())
                        return;
                    QVariant value = decl.toObject().value(QStringLiteral("defaultValue")).toVariant();
                    const QSettings s;
                    const QString qkey = QStringLiteral("archModules/%1/settings/%2")
                                             .arg(out.info.id, key);
                    if (s.contains(qkey))
                        value = s.value(qkey);
                    out.androidSettings.insert(key, value);
                };
                if (settingsValue.isObject()) {
                    const QJsonObject settingsObj = settingsValue.toObject();
                    for (auto it = settingsObj.begin(); it != settingsObj.end(); ++it)
                        applyDecl(it.key(), it.value());
                } else if (settingsValue.isArray()) {
                    for (const QJsonValue &decl : settingsValue.toArray())
                        applyDecl(decl.toObject().value(QStringLiteral("key")).toString(), decl);
                }
            } else {
                if (!obj.value("id").toString().isEmpty())
                    out.info.id = obj.value("id").toString();
                if (!obj.value("name").toString().isEmpty())
                    out.info.name = obj.value("name").toString();
                if (!obj.value("version").toString().isEmpty())
                    out.info.version = obj.value("version").toString();
                out.info.author = obj.value("author").toString();
                out.info.description = obj.value("description").toString();
                const QString mainRel = obj.value("main").toString();
                if (!mainRel.isEmpty()) {
                    if (!isSafeRelativeEntry(mainRel)) {
                        out.info.loadError = tr("Manifest entry path is not allowed.");
                        return false;
                    }
                    entryJs = fi.absoluteFilePath() + QLatin1Char('/') + mainRel;
                }
            }
        }
    }

    QSettings settings;
    out.info.enabled =
        settings.value(QStringLiteral("archModules/%1/enabled").arg(out.info.id), true).toBool();

    if (!QFileInfo::exists(entryJs)) {
        out.info.loadError = tr("Missing JavaScript entry point.");
        return false;
    }

    QFile scriptFile(entryJs);
    if (!scriptFile.open(QIODevice::ReadOnly)) {
        out.info.loadError = tr("Cannot read module script.");
        return false;
    }
    const QByteArray scriptBytes = scriptFile.readAll();
    if (!androidSha256.isEmpty()) {
        const QString actual =
            QString::fromLatin1(QCryptographicHash::hash(scriptBytes, QCryptographicHash::Sha256).toHex());
        if (actual != androidSha256) {
            out.info.loadError = tr("Script SHA-256 does not match the package manifest.");
            return false;
        }
    }
    QString script = QString::fromUtf8(scriptBytes);
    if (script.startsWith(QChar(0xFEFF))) // UTF-8 BOM, tolerated by Android packages
        script.remove(0, 1);

    auto *engine = new QJSEngine(this);
    auto *bridge = new ArchNetBridge(m_net, engine);
    engine->globalObject().setProperty(QStringLiteral("__archNet"), engine->newQObject(bridge));

    const QJSValue boot = engine->evaluate(QString::fromLatin1(kCommonJsBootstrap));
    if (boot.isError()) {
        out.info.loadError = boot.toString();
        engine->deleteLater();
        return false;
    }

    const QJSValue res = engine->evaluate(script, entryJs);
    if (res.isError()) {
        out.info.loadError = res.toString();
        engine->deleteLater();
        return false;
    }

    // Android-style modules (async fetch, (song, context) signatures)
    // are adapted in place; PC-native modules pass through by their
    // declared parameter counts.
    const QJSValue compat =
        engine->evaluate(QString::fromLatin1(kAndroidCompatBootstrap), QStringLiteral("arch-compat"));
    if (compat.isError()) {
        out.info.loadError = compat.toString();
        engine->deleteLater();
        return false;
    }

    const QJSValue exportsVal =
        engine->globalObject().property(QStringLiteral("module")).property(QStringLiteral("exports"));
    for (const char *cap : kKnownCapabilities) {
        const QString name = QLatin1String(cap);
        if (exportsVal.property(name).isCallable())
            out.info.capabilities << name;
    }

    out.info.loaded = true;
    out.engine = engine;
    return true;
}

bool ArchModuleManager::importModuleFile(const QString &sourcePath, QString *errorOut) {
    if (m_inFlight > 0) {
        if (errorOut)
            *errorOut = tr("A module call is in progress. Try again in a moment.");
        return false;
    }
    QFileInfo src(sourcePath);
    if (!src.exists()) {
        if (errorOut)
            *errorOut = tr("File does not exist.");
        return false;
    }

    const QString destDir = modulesDir();
    QDir().mkpath(destDir);

    if (src.suffix().compare(QStringLiteral("js"), Qt::CaseInsensitive) == 0) {
        const QString target = destDir + QLatin1Char('/') + src.fileName();
        QFile::remove(target);
        if (!QFile::copy(sourcePath, target)) {
            if (errorOut)
                *errorOut = tr("Could not copy JS module into %1").arg(destDir);
            return false;
        }
        reloadModules();
        return true;
    }


    QFile probe(sourcePath);
    QByteArray head;
    if (probe.open(QIODevice::ReadOnly))
        head = probe.read(2);
    if (head == "PK") {
        const QString dirName = safeArchDirName(src.completeBaseName());
        if (dirName.isEmpty()) {
            if (errorOut)
                *errorOut = tr("Invalid .arch file name.");
            return false;
        }
        const QString unpackDir = destDir + QLatin1Char('/') + dirName;
        // Unpacked beside the modules folder (same volume, never scanned)
        // so a bad archive leaves the installed module untouched.
        const QString stagingDir =
            QFileInfo(destDir).absolutePath() + QStringLiteral("/.arch-import-") + dirName;
        QDir(stagingDir).removeRecursively();
        QDir().mkpath(stagingDir);
        if (!extractZipToDirectory(sourcePath, stagingDir)) {
            QDir(stagingDir).removeRecursively();
            if (errorOut)
                *errorOut = tr("Failed to unpack .arch archive.");
            return false;
        }
        const QString asideDir = stagingDir + QStringLiteral(".old");
        QDir(asideDir).removeRecursively();
        const bool hadModule = QFileInfo::exists(unpackDir);
        if ((hadModule && !QDir().rename(unpackDir, asideDir)) || !QDir().rename(stagingDir, unpackDir)) {
            if (hadModule && !QFileInfo::exists(unpackDir))
                QDir().rename(asideDir, unpackDir);
            QDir(stagingDir).removeRecursively();
            if (errorOut)
                *errorOut = tr("Could not replace the installed module in %1").arg(destDir);
            return false;
        }
        QDir(asideDir).removeRecursively();
        reloadModules();
        return true;
    }

    const QString target = destDir + QLatin1Char('/') + src.completeBaseName() + QStringLiteral(".js");
    QFile::remove(target);
    if (!QFile::copy(sourcePath, target)) {
        if (errorOut)
            *errorOut = tr("Could not copy module into %1").arg(destDir);
        return false;
    }
    reloadModules();
    return true;
}

void ArchModuleManager::setModuleEnabled(const QString &moduleId, bool enabled) {
    QSettings settings;
    settings.setValue(QStringLiteral("archModules/%1/enabled").arg(moduleId), enabled);
    for (int i = 0; i < m_modules.size(); ++i) {
        if (m_modules[i].id == moduleId)
            m_modules[i].enabled = enabled;
        if (i < m_loaded.size() && m_loaded[i].info.id == moduleId)
            m_loaded[i].info.enabled = enabled;
    }
    emit modulesChanged();
}

QVariantMap ArchModuleManager::trackToMap(const Track &t) {
    QVariantMap m;
    m["id"] = t.id;
    m["title"] = t.title;
    m["artist"] = t.artist;
    m["album"] = t.album;
    m["albumId"] = t.albumId;
    m["durationSec"] = t.durationSec;
    m["artworkUrl"] = t.artworkUrl;
    m["source"] = t.source == TrackSource::Spotify ? QStringLiteral("spotify")
                                                   : QStringLiteral("youtube");
    return m;
}

Track ArchModuleManager::mapToTrack(const QVariantMap &m) {
    Track t;
    t.source = m.value("source").toString().compare(QStringLiteral("spotify"), Qt::CaseInsensitive)
                       == 0
                   ? TrackSource::Spotify
                   : TrackSource::YouTube;
    t.id = m.value("id").toString();
    t.title = m.value("title").toString();
    t.artist = m.value("artist").toString();
    t.album = m.value("album").toString();
    t.albumId = m.value("albumId").toString();
    t.durationSec = m.value("durationSec").toInt();
    t.artworkUrl = m.value("artworkUrl").toString();
    t.canvasUrl = m.value("canvasUrl").toString();
    return t;
}

QVariant ArchModuleManager::callModuleFunction(LoadedModule &mod, const QString &fnName,
                                               const QVariantMap &arg) {
    if (!mod.engine || !mod.info.enabled || !mod.info.loaded)
        return {};
    const QJSValue exportsVal = mod.engine->globalObject()
                                    .property(QStringLiteral("module"))
                                    .property(QStringLiteral("exports"));
    QJSValue fn = exportsVal.property(fnName);
    if (!fn.isCallable())
        return {};

    QVariantMap enriched = arg;
    enriched.insert(QStringLiteral("__archSettings"), mod.androidSettings);
    const QJSValue res = fn.call({mod.engine->toScriptValue(enriched)});
    if (res.isError()) {
        qWarning() << "[arch-module]" << mod.info.id << fnName << res.toString();
        return {};
    }
    return settlePromise(mod, res);
}

QVariant ArchModuleManager::settlePromise(LoadedModule &mod, const QJSValue &value)
{
    if (!value.isObject() || !value.property(QStringLiteral("then")).isCallable())
        return value.toVariant();
    QJSEngine *engine = mod.engine;
    engine->globalObject().setProperty(QStringLiteral("__archPromise"), value);
    const QJSValue reg = engine->evaluate(QStringLiteral(
        "__archSettle={done:false,result:undefined,error:''};"
        "__archPromise.then(function(r){__archSettle.done=true;__archSettle.result=r;},"
        "function(e){__archSettle.done=true;__archSettle.error=String(e);});"));
    if (reg.isError()) {
        qWarning() << "[arch-module]" << mod.info.id << "promise register:" << reg.toString();
        return {};
    }
    // QV4 runs promise jobs from its event-loop integration: pump until
    // the handlers above fire (Android modules are async throughout).
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 20000) {
        const QJSValue settle =
            engine->globalObject().property(QStringLiteral("__archSettle"));
        if (settle.property(QStringLiteral("done")).toBool())
            break;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    const QJSValue settle = engine->globalObject().property(QStringLiteral("__archSettle"));
    if (!settle.isObject() || !settle.property(QStringLiteral("done")).toBool()) {
        qWarning() << "[arch-module]" << mod.info.id << "promise did not settle in 20s";
        return {};
    }
    const QString error = settle.property(QStringLiteral("error")).toString();
    if (!error.isEmpty()) {
        qWarning() << "[arch-module]" << mod.info.id << "promise rejected:" << error;
        return {};
    }
    return settle.property(QStringLiteral("result")).toVariant();
}

QVariant ArchModuleManager::callModuleSearch(LoadedModule &mod, const QString &query) {
    if (!mod.engine || !mod.info.enabled || !mod.info.loaded)
        return {};
    const QJSValue exportsVal = mod.engine->globalObject()
                                    .property(QStringLiteral("module"))
                                    .property(QStringLiteral("exports"));
    QJSValue fn = exportsVal.property(QStringLiteral("searchTracks"));
    if (!fn.isCallable())
        return {};
    mod.engine->globalObject().setProperty(QStringLiteral("__archSettingsForSearch"),
                                            mod.engine->toScriptValue(mod.androidSettings));
    const QJSValue res = fn.call({QJSValue(query)});
    if (res.isError())
        return {};
    return settlePromise(mod, res);
}

QVector<Track> ArchModuleManager::searchTracks(const QString &query) {
    CallGuard guard(m_inFlight);
    QVector<Track> out;
    for (LoadedModule &mod : m_loaded) {
        if (!mod.info.enabled || !mod.info.capabilities.contains(QStringLiteral("searchTracks")))
            continue;
        const QVariantList list = callModuleSearch(mod, query).toList();
        for (const QVariant &v : list) {
            const Track t = mapToTrack(v.toMap());
            if (!t.title.isEmpty())
                out.push_back(t);
        }
    }
    return out;
}

bool ArchModuleManager::getTrackMetadata(const Track &track, Track &outEnriched) {
    CallGuard guard(m_inFlight);
    for (LoadedModule &mod : m_loaded) {
        if (!mod.info.enabled
            || !mod.info.capabilities.contains(QStringLiteral("getTrackMetadata"))) {
            continue;
        }
        const QVariantMap res =
            callModuleFunction(mod, QStringLiteral("getTrackMetadata"), trackToMap(track)).toMap();
        if (res.isEmpty())
            continue;
        outEnriched = track;
        if (!res.value("title").toString().isEmpty())
            outEnriched.title = res.value("title").toString();
        if (!res.value("artist").toString().isEmpty())
            outEnriched.artist = res.value("artist").toString();
        if (!res.value("album").toString().isEmpty())
            outEnriched.album = res.value("album").toString();
        if (!res.value("artworkUrl").toString().isEmpty())
            outEnriched.artworkUrl = res.value("artworkUrl").toString();
        if (!res.value("canvasUrl").toString().isEmpty())
            outEnriched.canvasUrl = res.value("canvasUrl").toString();
        if (res.value("year").toInt() > 0)
            outEnriched.year = res.value("year").toInt();
        if (!res.value("genre").toString().isEmpty())
            outEnriched.genre = res.value("genre").toString();
        return true;
    }
    return false;
}

QVector<Track> ArchModuleManager::getAlbum(const QString &albumId, const QString &title,
                                           const QString &artist) {
    CallGuard guard(m_inFlight);
    for (LoadedModule &mod : m_loaded) {
        if (!mod.info.enabled || !mod.info.capabilities.contains(QStringLiteral("getAlbum")))
            continue;
        QVariantMap arg;
        arg["albumId"] = albumId;
        arg["title"] = title;
        arg["artist"] = artist;
        const QVariantList list = callModuleFunction(mod, QStringLiteral("getAlbum"), arg).toList();
        QVector<Track> out;
        for (const QVariant &v : list) {
            const Track t = mapToTrack(v.toMap());
            if (!t.title.isEmpty())
                out.push_back(t);
        }
        if (!out.isEmpty())
            return out;
    }
    return {};
}

bool ArchModuleManager::getLyrics(const Track &track, QString &outLyrics, QString &outProvider) {
    CallGuard guard(m_inFlight);
    for (LoadedModule &mod : m_loaded) {
        if (!mod.info.enabled || !mod.info.capabilities.contains(QStringLiteral("getLyrics")))
            continue;
        const QVariant res =
            callModuleFunction(mod, QStringLiteral("getLyrics"), trackToMap(track));
        if (res.typeId() == QMetaType::QString && !res.toString().trimmed().isEmpty()) {
            outLyrics = res.toString();
            outProvider = mod.info.name;
            return true;
        }
        const QVariantMap map = res.toMap();
        const QString text = map.value("lyrics").toString().trimmed();
        if (!text.isEmpty()) {
            outLyrics = text;
            outProvider = mod.info.name;
            return true;
        }
    }
    return false;
}

bool ArchModuleManager::getCanvas(const Track &track, QString &outCanvasUrl) {
    CallGuard guard(m_inFlight);
    for (LoadedModule &mod : m_loaded) {
        if (!mod.info.enabled || !mod.info.capabilities.contains(QStringLiteral("getCanvas")))
            continue;
        const QVariant res =
            callModuleFunction(mod, QStringLiteral("getCanvas"), trackToMap(track));
        const QString url = res.typeId() == QMetaType::QString
                                ? res.toString().trimmed()
                                : res.toMap().value("url").toString().trimmed();
        if (!url.isEmpty()) {
            outCanvasUrl = url;
            return true;
        }
    }
    return false;
}

QString ArchModuleManager::getTrackStreamUrl(const Track &track) {
    CallGuard guard(m_inFlight);
    for (LoadedModule &mod : m_loaded) {
        if (!mod.info.enabled
            || !mod.info.capabilities.contains(QStringLiteral("getTrackStreamUrl"))) {
            continue;
        }
        const QVariant res =
            callModuleFunction(mod, QStringLiteral("getTrackStreamUrl"), trackToMap(track));
        const QString url = res.typeId() == QMetaType::QString
                                ? res.toString().trimmed()
                                : res.toMap().value("url").toString().trimmed();
        if (!url.isEmpty())
            return url;
    }
    return {};
}

QString ArchModuleManager::getHiResStreamUrl(const Track &track) {
    CallGuard guard(m_inFlight);
    for (LoadedModule &mod : m_loaded) {
        if (!mod.info.enabled
            || !mod.info.capabilities.contains(QStringLiteral("getHiResStreamUrl"))) {
            continue;
        }
        const QVariant res =
            callModuleFunction(mod, QStringLiteral("getHiResStreamUrl"), trackToMap(track));
        const QString url = res.typeId() == QMetaType::QString
                                ? res.toString().trimmed()
                                : res.toMap().value("url").toString().trimmed();
        if (!url.isEmpty())
            return url;
    }
    return {};
}

} // namespace moodify

#include "ArchModuleManager.moc"

