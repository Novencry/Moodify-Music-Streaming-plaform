#pragma once

#include "Track.h"

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QVector>



class QNetworkAccessManager;
class QNetworkReply;
namespace moodify {





class DeezerAlbumClient : public QObject
{
    Q_OBJECT
public:
    explicit DeezerAlbumClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void fetchAlbumTracks(const QString &albumTitle, const QString &artistHint);

signals:
    void albumTracksLoaded(const QString &albumTitle, const QString &artist,
                           const QVector<Track> &tracks);
    void albumFetchFailed(const QString &albumTitle, const QString &error);

private:
    void requestSearch(const QString &term, quint64 generation);
    void onSearchReply(QNetworkReply *reply);
    void onAlbumReply(QNetworkReply *reply);
    void requestTracks(int index);
    void onTracksReply(QNetworkReply *reply);
    void appendTrackItems(const QJsonArray &items);
    void finishPendingTracks();
    void fail(const QString &error);

    QNetworkAccessManager *m_network = nullptr;
    QString m_albumTitle;
    QString m_artistHint;
    QString m_albumId;
    QString m_albumName;
    QString m_albumArtist;
    QString m_artworkUrl;
    int m_albumYear = 0;
    bool m_retriedTitleOnly = false;
    quint64 m_generation = 0;
    QNetworkReply *m_currentReply = nullptr;

    struct PendingTrack {
        int disc = 1;
        int number = 0;
        Track track;
    };
    QVector<PendingTrack> m_pendingTracks;
};

} // namespace moodify

