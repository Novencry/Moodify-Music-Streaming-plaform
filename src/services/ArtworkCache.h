#pragma once

#include "Track.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QVector>



class QNetworkAccessManager;
class QTimer;
namespace moodify {





class ArtworkCache : public QObject
{
    Q_OBJECT
public:
    static ArtworkCache *instance();

    void requestArtwork(const Track &track);
    void requestArtwork(const QString &key, const QString &url);

    // Re-fetch artwork for a previously requested key if it is no longer
    // cached (evicted or never loaded). No-op while a fetch is in flight or
    // within a short cooldown after a failure.
    void ensureArtwork(const QString &key);




    QPixmap artworkFor(const QString &key, int size);



    QImage artworkImageFor(const QString &key) const;

    static QString keyFor(const Track &track);

signals:

    void artworkReady(const QString &key);

private:
    explicit ArtworkCache(QObject *parent = nullptr);
    void fetch(const QString &key, const QString &url, const QString &requestKey);

    QNetworkAccessManager *m_network = nullptr;
    QHash<QString, QPixmap> m_artwork;
    QHash<QString, QPixmap> m_scaled;
    QSet<QString> m_requested;
    QHash<QString, QString> m_urlsByKey;
    QHash<QString, qint64> m_lastFailureMs;
    QVector<QString> m_artworkOrder;
    QTimer *m_repaintTimer = nullptr;
};

} // namespace moodify

