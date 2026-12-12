#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include "Track.h"



class QJSEngine;
class QJSValue;
class QNetworkAccessManager;
namespace moodify {



struct ArchModuleInfo {
    QString id;
    QString name;
    QString version;
    QString author;
    QString description;
    QString filePath;
    QStringList capabilities;
    bool enabled = true;
    bool loaded = false;
    QString loadError;
};



class ArchModuleManager : public QObject {
    Q_OBJECT
public:
    explicit ArchModuleManager(QNetworkAccessManager *network, QObject *parent = nullptr);
    ~ArchModuleManager() override;

    static QString modulesDir();

    bool reloadModules();
    bool importModuleFile(const QString &sourcePath, QString *errorOut = nullptr);
    void setModuleEnabled(const QString &moduleId, bool enabled);
    QVector<ArchModuleInfo> modules() const { return m_modules; }

    QVector<Track> searchTracks(const QString &query);
    bool getTrackMetadata(const Track &track, Track &outEnriched);
    QVector<Track> getAlbum(const QString &albumId, const QString &title, const QString &artist);
    bool getLyrics(const Track &track, QString &outLyrics, QString &outProvider);
    bool getCanvas(const Track &track, QString &outCanvasUrl);
    QString getTrackStreamUrl(const Track &track);
    QString getHiResStreamUrl(const Track &track);

signals:
    void modulesChanged();

private:
    struct LoadedModule {
        ArchModuleInfo info;
        QJSEngine *engine = nullptr;
        // Android .arch manifest settings defaults (with QSettings
        // overrides), handed to wrapped modules as context.settings.
        QVariantMap androidSettings;
    };

    bool clearLoaded();
    bool loadSingleModule(const QString &dirOrFile, LoadedModule &out);
    QVariant callModuleFunction(LoadedModule &mod, const QString &fnName,
                                const QVariantMap &arg);
    // Android modules are async (Promises): pump the event loop until
    // the returned promise settles, then hand back its value.
    QVariant settlePromise(LoadedModule &mod, const QJSValue &value);
    QVariant callModuleSearch(LoadedModule &mod, const QString &query);
    static QVariantMap trackToMap(const Track &t);
    static Track mapToTrack(const QVariantMap &m);

    QNetworkAccessManager *m_net = nullptr;
    QVector<ArchModuleInfo> m_modules;
    QVector<LoadedModule> m_loaded;
    int m_inFlight = 0;
};

} // namespace moodify

