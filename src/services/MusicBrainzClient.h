#pragma once

#include <QObject>
#include <QQueue>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace moodify {

class MusicBrainzClient : public QObject
{
    Q_OBJECT
public:
    explicit MusicBrainzClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void fetch(const QString &key, const QString &title, const QString &artist);

signals:
    void ready(const QString &key, const QString &genre, const QString &coverArtUrl);
    void failed(const QString &key);

private:
    struct Pending {
        QString key;
        QString title;
        QString artist;
    };

    void startNext();
    void onReply(QNetworkReply *reply);

    QNetworkAccessManager *m_network = nullptr;
    QTimer *m_spacingTimer = nullptr;
    QQueue<Pending> m_pending;
    Pending m_current;
    bool m_inFlight = false;
    qint64 m_lastStartMs = 0;
};

} // namespace moodify
