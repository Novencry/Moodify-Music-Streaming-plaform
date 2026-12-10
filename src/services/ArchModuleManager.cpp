#include "ArchModuleManager.h"

#include <QDir>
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
        if (!m_net || url.isEmpty()) {
            res["ok"] = false;
            res["status"] = 0;
            res["body"] = QString();
            return res;
        }

        QNetworkRequest req{QUrl(url)};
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
)JS";

const char *const kKnownCapabilities[] = {
    "searchTracks", "getTrackMetadata", "getAlbum", "getLyrics", "getCanvas", "getTrackStreamUrl",
    "getHiResStreamUrl"
};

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

void ArchModuleManager::clearLoaded() {
    for (LoadedModule &m : m_loaded) {
        if (m.engine) {
            m.engine->deleteLater();
            m.engine = nullptr;
        }
    }
    m_loaded.clear();
    m_modules.clear();
}

void ArchModuleManager::reloadModules() {
    clearLoaded();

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
}

bool ArchModuleManager::loadSingleModule(const QString &dirOrFile, LoadedModule &out) {
    QFileInfo fi(dirOrFile);
    QString entryJs;
    QString manifestPath;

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
            if (!obj.value("id").toString().isEmpty())
                out.info.id = obj.value("id").toString();
            if (!obj.value("name").toString().isEmpty())
                out.info.name = obj.value("name").toString();
            if (!obj.value("version").toString().isEmpty())
                out.info.version = obj.value("version").toString();
            out.info.author = obj.value("author").toString();
            out.info.description = obj.value("description").toString();
            const QString mainRel = obj.value("main").toString();
            if (!mainRel.isEmpty())
                entryJs = fi.absoluteFilePath() + QLatin1Char('/') + mainRel;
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
    const QString script = QString::fromUtf8(scriptFile.readAll());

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
        const QString unpackDir = destDir + QLatin1Char('/') + src.completeBaseName();
        QDir(unpackDir).removeRecursively();
        QDir().mkpath(unpackDir);

        QProcess proc;
        proc.start(QStringLiteral("powershell"),
                   {QStringLiteral("-NoProfile"), QStringLiteral("-Command"),
                    QStringLiteral("Expand-Archive -LiteralPath '%1' -DestinationPath '%2' -Force")
                        .arg(QString(sourcePath).replace('\'', "''"),
                             QString(unpackDir).replace('\'', "''"))});
        if (!proc.waitForFinished(15000) || proc.exitCode() != 0) {
            if (errorOut)
                *errorOut = tr("Failed to unpack .arch archive.");
            return false;
        }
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

    const QJSValue res = fn.call({mod.engine->toScriptValue(arg)});
    if (res.isError()) {
        qWarning() << "[arch-module]" << mod.info.id << fnName << res.toString();
        return {};
    }
    return res.toVariant();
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
    const QJSValue res = fn.call({QJSValue(query)});
    if (res.isError())
        return {};
    return res.toVariant();
}

QVector<Track> ArchModuleManager::searchTracks(const QString &query) {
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

