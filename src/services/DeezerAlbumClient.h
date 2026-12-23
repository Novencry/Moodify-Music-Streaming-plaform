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
    // Same result signals, for a release whose Deezer id is known (the
    // artist page's discography): no title search, so no wrong edition.
    void fetchAlbumById(const QString &albumId, const QString &albumTitle,
                        const QString &artistHint);

    // Free, keyless track search (/search/track) — a fallback source
    // for pages that have no Spotify results. Results carry no audio
    // URL (the 30 s Deezer preview is deliberately not used); like
    // Spotify tracks they resolve through yt-dlp by search query.
    void searchTracks(const QString &query, int limit = 25);

    // Abandon an in-flight track search: aborts the reply and
    // invalidates its generation (including a parse already queued
    // on the thread pool). Emits no signals.
    void cancelSearch();

signals:
    void albumTracksLoaded(const QString &albumTitle, const QString &artist,
                           const QVector<Track> &tracks);
    void albumFetchFailed(const QString &albumTitle, const QString &error);
    void trackSearchLoaded(const QVector<Track> &tracks);
    void trackSearchFailed(const QString &error);

private:
    // Resets per-fetch state and cancels the running fetch; returns the
    // new fetch's generation.
    quint64 beginFetch(const QString &albumTitle, const QString &artistHint);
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
    quint64 m_searchGeneration = 0;
    QNetworkReply *m_searchReply = nullptr;

    struct PendingTrack {
        int disc = 1;
        int number = 0;
        Track track;
    };
    QVector<PendingTrack> m_pendingTracks;
};

} // namespace moodify

