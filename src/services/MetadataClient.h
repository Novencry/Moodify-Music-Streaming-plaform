#pragma once

#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QString>

#include "Track.h"



class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
namespace moodify {

class MusicBrainzClient;


struct TrackMetadata {
    QString title;
    QString artist;
    QString album;
    QString genre;
    QString artworkUrl;
    int year = 0;

    bool hasData() const { return !album.isEmpty() || !artworkUrl.isEmpty() || year > 0; }
};

Q_DECLARE_METATYPE(TrackMetadata)


class MetadataClient : public QObject {
    Q_OBJECT
public:
    explicit MetadataClient(QNetworkAccessManager *network, QObject *parent = nullptr);
    ~MetadataClient() override;

    void fetch(const Track &track, bool force = false);
    void cancel();

signals:
    void metadataReady(const Track &track, const TrackMetadata &metadata);
    void metadataFailed(const Track &track, const QString &error);

private:
    void startPending();
    void sendRequest(const Track &track);
    void handleReply(const Track &track, QNetworkReply *reply);
    void finishWithMusicBrainz(const Track &track, const TrackMetadata &base);
    void insertCache(const Track &track, const TrackMetadata &metadata);
    // Persisted cache (metadata-cache.json): the in-memory map alone
    // re-ran an iTunes+MusicBrainz lookup for every track each launch.
    void loadDiskCache();
    void saveDiskCache();

    QNetworkAccessManager *m_network = nullptr;
    QNetworkReply *m_reply = nullptr;
    QTimer *m_delayTimer = nullptr;

    Track m_pendingTrack;
    bool m_hasPending = false;

    QHash<QString, TrackMetadata> m_cache;
    QTimer *m_cacheSaveTimer = nullptr;
    qint64 m_lastRequestMs = 0;
    quint64 m_generation = 0;

    MusicBrainzClient *m_musicBrainz = nullptr;
    Track m_mbTrack;
    TrackMetadata m_mbBase;
    QString m_mbKey;
    bool m_waitingForMusicBrainz = false;
};

} // namespace moodify

