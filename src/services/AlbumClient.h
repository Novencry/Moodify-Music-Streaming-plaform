#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QVector>



class QNetworkAccessManager;
class QNetworkReply;
namespace moodify {





class AlbumClient : public QObject
{
    Q_OBJECT
public:
    explicit AlbumClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void fetchAlbumTracks(const QString &albumTitle, const QString &artistHint);

signals:
    void albumTracksLoaded(const QString &albumTitle, const QString &artist,
                           const QVector<Track> &tracks);
    void albumFetchFailed(const QString &albumTitle, const QString &error);

private:
    void requestSearch(const QString &term, quint64 generation);
    void onSearchReply(QNetworkReply *reply);
    void onLookupReply(QNetworkReply *reply);
    void fail(const QString &error);

    QNetworkAccessManager *m_network = nullptr;
    QString m_albumTitle;
    QString m_artistHint;
    QString m_matchedArtist;
    bool m_retriedTitleOnly = false;
    quint64 m_generation = 0;
    QNetworkReply *m_currentReply = nullptr;
};

} // namespace moodify

