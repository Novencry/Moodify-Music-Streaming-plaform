#pragma once

#include "Track.h"

#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>
#include <QVector>

namespace moodify {

// Keyless real-catalog recommendations for Discover Weekly: Deezer
// artist radio (search artist -> /radio/{id}/tracks) and iTunes Search
// by genre — both return real, resolvable songs instead of the demo
// catalog. Results are handed back as Tracks (YouTube-sourced ids with
// deezer_/itunes_ prefixes; playback resolves them by title/artist as
// usual). Owned by Backend (lazy getter), shared NAM injected.
class RecommendationClient : public QObject
{
    Q_OBJECT
public:
    explicit RecommendationClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void fetchRecommendations(const QStringList &seedArtists, const QStringList &seedGenres,
                              int generation);

    // Response parsers (unit tested with fixtures).
    static QVector<Track> parseDeezerRadioTracks(const QJsonArray &data);
    static QVector<Track> parseItunesSearchResults(const QJsonArray &results);

signals:
    void recommendationsReady(int generation, const QVector<Track> &tracks);
    void recommendationsFailed(int generation, const QString &error);

private:
    void onArtistSearchReply(QNetworkReply *reply, const QString &artist, int generation);
    void onRadioReply(QNetworkReply *reply, int generation);
    void onItunesReply(QNetworkReply *reply, int generation);
    void sourceFinished(int generation);
    void failSource(int generation, const QString &error);

    QNetworkAccessManager *m_network = nullptr;
    int m_generation = 0;
    int m_pending = 0;
    QVector<Track> m_collected;
    QString m_lastError;
};

} // namespace moodify
