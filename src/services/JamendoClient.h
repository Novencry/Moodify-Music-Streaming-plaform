#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;

namespace moodify {

class JamendoClient : public QObject
{
    Q_OBJECT
public:
    explicit JamendoClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    bool isConfigured() const;
    void searchTracks(const QString &query, int limit = 20);

    // Abandon an in-flight search: aborts the reply and invalidates
    // its generation. Emits no signals.
    void cancelSearch();

signals:
    void tracksLoaded(const QString &query, const QVector<Track> &tracks);
    void searchFailed(const QString &query, const QString &error);

private:
    QString clientId() const;

    QNetworkAccessManager *m_network = nullptr;
    QNetworkReply *m_currentReply = nullptr;
    quint64 m_generation = 0;
};

} // namespace moodify
