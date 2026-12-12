#pragma once

#include "Track.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;

namespace moodify {

// Live radio stations from radio-browser.info (no key, no account):
// station name search returning directly playable stream URLs. A
// station arrives as a Track in the Jamendo shape — source YouTube
// (the enum has only YouTube/Spotify) with the stream URL in
// localFile, id "radiobrowser:<stationuuid>", durationSec 0 (live).
// Pure parser is split out for unit tests.
class RadioBrowserClient : public QObject
{
    Q_OBJECT
public:
    explicit RadioBrowserClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void searchStations(const QString &query, int limit = 15);

    // Abandon an in-flight search: aborts the reply and invalidates
    // its generation. Emits no signals.
    void cancelSearch();

    // radio-browser.info etiquette: one GET /json/url/{uuid} per
    // listen start so click counts (which rank stations) stay honest.
    // Fire-and-forget; the answer is ignored.
    void registerClick(const QString &stationUuid);

    static QVector<Track> parseStations(const QByteArray &payload);

signals:
    void tracksLoaded(const QString &query, const QVector<Track> &tracks);
    void searchFailed(const QString &query, const QString &error);

private:
    void sendSearch(const QString &query, int limit, quint64 generation, int attempt);

    QNetworkAccessManager *m_network = nullptr;
    QNetworkReply *m_currentReply = nullptr;
    quint64 m_generation = 0;
    int m_mirror = 0;
};

} // namespace moodify
