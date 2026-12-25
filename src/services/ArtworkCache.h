#pragma once

#include "Track.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <QVector>


class QNetworkAccessManager;
class QWidget;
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

    // Register a widget that paints artwork for `key`, so only that
    // widget (not every widget in the app) is repainted when the artwork
    // arrives. Registration is idempotent and dead widgets are pruned
    // lazily; stale registrations for keys a widget no longer shows only
    // cost one extra update() for that key.
    void registerInterest(const QString &key, const QWidget *widget);



    QImage artworkImageFor(const QString &key) const;

    // Bytes held by covers larger than card size; kept under a budget.
    qint64 fullSizeBytes() const { return m_fullSizeBytes; }

    static QString keyFor(const Track &track);

signals:

    void artworkReady(const QString &key);

private:
    explicit ArtworkCache(QObject *parent = nullptr);
    void load(const QString &key);
    void setCover(const QString &key, const QPixmap &pixmap);
    void removeScaled(const QString &key, int largerThan);
    void shrink(const QString &key);
    void shrinkOldCovers();
    void fetch(const QString &key, const QString &url, const QString &requestKey);
    // Persistent disk cache (CacheLocation/artwork, one PNG per
    // cover+URL hash): often-seen covers survive restarts instead
    // of being refetched every launch. loadFromDisk schedules the
    // decode on the pool and returns true when a file exists (the
    // caller then skips the network; a corrupt file falls back to
    // fetch()). saveToDisk writes decoded artwork back, pruning
    // the oldest files past the size cap.
    static QString diskCacheDir();
    QString diskFilePath(const QString &requestKey) const;
    bool loadFromDisk(const QString &key, const QString &url, const QString &requestKey);
    void saveToDisk(const QString &requestKey, const QImage &image);
    // GUI-thread insertion shared by the network and disk paths.
    void applyDecodedArtwork(const QString &key, const QString &sourceUrl,
                             const QString &requestKey, int httpStatus, const QImage &image,
                             const QHash<int, QImage> &variants, bool persist);

    QNetworkAccessManager *m_network = nullptr;
    // Dedicated decode pool: artwork decoding must not queue behind
    // search-preparation and other global-pool work on slow machines.
    QThreadPool m_decodePool;
    QHash<QString, QPixmap> m_artwork;
    // Covers kept larger than card size, least recently shown large first.
    // Over the budget they shrink to card size, and load again from disk
    // when shown large.
    QStringList m_fullSize;
    qint64 m_fullSizeBytes = 0;
    QHash<QString, qint64> m_shrunkAtMs;
    QHash<QString, QPixmap> m_scaled;
    // Worker-thread pre-scaled square QImages ("key|size") for the
    // common paint sizes, generated during decode so artworkFor()
    // usually converts a ready image instead of running a smooth
    // scale on the GUI thread in the middle of a paint pass.
    QHash<QString, QImage> m_scaledImages;
    QSet<QString> m_requested;
    QHash<QString, QString> m_urlsByKey;
    QHash<QString, qint64> m_lastFailureMs;
    QVector<QString> m_artworkOrder;
    // Per-key access counts (paint hits + requests): eviction drops
    // the least-accessed cover instead of the oldest-inserted, so
    // frequently seen artwork stays resident.
    QHash<QString, int> m_accessCounts;
    // QList (not QSet): QPointer has no qHash in Qt 6.8, and the per-key
    // lists are tiny (a handful of widgets), so linear dedup is fine.
    QHash<QString, QList<QPointer<QWidget>>> m_interested;
};

} // namespace moodify

