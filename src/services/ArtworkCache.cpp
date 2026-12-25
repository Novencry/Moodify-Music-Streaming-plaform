#include "ArtworkCache.h"

#include <QApplication>
#include <QDateTime>
#include <QMetaObject>
#include <QThreadPool>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QWidget>

#include <algorithm>
#include <filesystem>



namespace moodify {
namespace {
// Cards ask for this size; anything larger is only for headers and players.
constexpr int kCardCover = 160;
constexpr qint64 kFullSizeBudget = 16LL * 1024 * 1024;
// Up to here a cover looks no better at full size than at card size.
constexpr int kBarelyLarger = 192;

int quantizeCoverSize(int size)
{
    static const int buckets[] = {16, 24, 32, 40, 48, 56, 64, 80, 96, 128,
                                  160, 192, 224, 256, 320, 384, 512};
    for (const int bucket : buckets) {
        if (size <= bucket)
            return bucket;
    }
    return 512;
}

// Center-cropped square variant at `size`, the QImage twin of the
// scaling artworkFor() does with QPixmap, run here, on the decode
// worker, so the GUI thread never smooth-scales during paint.
QImage squareVariant(const QImage &source, int size)
{
    const QImage expanded = source.scaled(size, size, Qt::KeepAspectRatioByExpanding,
                                          Qt::SmoothTransformation);
    QImage square(size, size,
                  expanded.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                             : QImage::Format_RGB32);
    square.fill(Qt::transparent);
    QPainter painter(&square);
    painter.drawImage((size - expanded.width()) / 2, (size - expanded.height()) / 2, expanded);
    painter.end();
    return square;
}


// Disk-cache cap for persisted artwork: past 256 MiB the oldest
// files (by mtime, touched on every hit) are deleted first.
void pruneArtworkCacheDir(const QString &dir)
{
    constexpr qint64 kMaxArtworkCacheBytes = 256LL * 1024 * 1024;
    QFileInfoList entries = QDir(dir).entryInfoList(QDir::Files);
    qint64 total = 0;
    for (const QFileInfo &info : std::as_const(entries))
        total += info.size();
    if (total <= kMaxArtworkCacheBytes)
        return;
    std::sort(entries.begin(), entries.end(),
              [](const QFileInfo &a, const QFileInfo &b) {
                  return a.lastModified() < b.lastModified();
              });
    for (const QFileInfo &info : std::as_const(entries)) {
        if (total <= kMaxArtworkCacheBytes)
            break;
        if (QFile::remove(info.absoluteFilePath()))
            total -= info.size();
    }
}

}

ArtworkCache *ArtworkCache::instance()
{
    static ArtworkCache *cache = new ArtworkCache(qApp);
    return cache;
}

ArtworkCache::ArtworkCache(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
{
    m_decodePool.setMaxThreadCount(4);
    QDir().mkpath(diskCacheDir());
}

void ArtworkCache::registerInterest(const QString &key, const QWidget *widget)
{
    if (key.isEmpty() || !widget)
        return;
    // Delegates paint through a const QStyleOptionViewItem::widget; we
    // only ever call update() on registered widgets.
    QList<QPointer<QWidget>> &list = m_interested[key];
    const QPointer<QWidget> pointer(const_cast<QWidget *>(widget));
    if (!list.contains(pointer))
        list.append(pointer);
}

QString ArtworkCache::keyFor(const Track &track)
{
    if (!track.coverKey.isEmpty())
        return track.coverKey;
    return defaultCoverKey(track);
}

void ArtworkCache::requestArtwork(const Track &track)
{
    requestArtwork(keyFor(track), track.artworkUrl);
}

void ArtworkCache::requestArtwork(const QString &key, const QString &url)
{
    if (key.isEmpty() || url.isEmpty())
        return;
    if (m_artwork.contains(key)) {
        m_accessCounts[key]++;
        return;
    }

    // Artwork URLs can come from remote peers; a file:// or UNC URL here
    // would make the network layer read local or SMB resources.
    const QString scheme = QUrl(url).scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return;

    QString normalized = url;
    if (normalized.contains(QLatin1String("vi_webp"))) {
        normalized.replace(QLatin1String("vi_webp"), QLatin1String("vi"));
        if (normalized.endsWith(QLatin1String(".webp")))
            normalized.chop(5), normalized += QLatin1String(".jpg");
    }
    if (normalized.contains(QLatin1String("i.ytimg.com/vi/"))) {
        static const QRegularExpression ytId(QStringLiteral("/vi/([^/]+)/"));
        const auto match = ytId.match(normalized);
        if (match.hasMatch())
            normalized = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg")
                             .arg(match.captured(1));
    }
    // No WebP image plugin is deployed, so .webp artwork can never decode.
    // Most artwork CDNs serve the same path as .jpg; ask for that instead.
    {
        QUrl parsed(normalized);
        QString path = parsed.path();
        if (path.endsWith(QStringLiteral(".webp"), Qt::CaseInsensitive)) {
            path.chop(5);
            path += QStringLiteral(".jpg");
            parsed.setPath(path);
            normalized = parsed.toString();
        }
    }
    if (m_urlsByKey.size() > 4000)
        m_urlsByKey.clear();
    m_urlsByKey.insert(key, normalized);
    const QString requestKey = key + QLatin1Char('|') + normalized;
    if (m_requested.contains(requestKey))
        return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const auto failedAt = m_lastFailureMs.constFind(key);
    if (failedAt != m_lastFailureMs.constEnd() && nowMs - *failedAt < 10000)
        return;
    if (m_requested.size() > 4000)
        m_requested.clear();
    m_requested.insert(requestKey);
    if (loadFromDisk(key, normalized, requestKey))
        return;
    fetch(key, normalized, requestKey);
}

void ArtworkCache::ensureArtwork(const QString &key)
{
    if (!key.isEmpty() && !m_artwork.contains(key))
        load(key);
}

void ArtworkCache::load(const QString &key)
{
    const QString url = m_urlsByKey.value(key);
    if (url.isEmpty())
        return;
    const QString requestKey = key + QLatin1Char('|') + url;
    if (m_requested.contains(requestKey))
        return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const auto failedAt = m_lastFailureMs.constFind(key);
    if (failedAt != m_lastFailureMs.constEnd() && nowMs - *failedAt < 10000)
        return;
    m_requested.insert(requestKey);
    if (loadFromDisk(key, url, requestKey))
        return;
    fetch(key, url, requestKey);
}

void ArtworkCache::setCover(const QString &key, const QPixmap &pixmap)
{
    const auto bytes = [](const QPixmap &cover) { return qint64(cover.width()) * cover.height() * 4; };
    if (m_fullSize.removeOne(key))
        m_fullSizeBytes -= bytes(m_artwork.value(key));
    if (pixmap.isNull()) {
        m_artwork.remove(key);
        return;
    }
    m_artwork.insert(key, pixmap);
    if (qMin(pixmap.width(), pixmap.height()) > kCardCover) {
        m_fullSize.append(key);
        m_fullSizeBytes += bytes(pixmap);
    }
}

void ArtworkCache::removeScaled(const QString &key, int largerThan)
{
    const QString prefix = key + QLatin1Char('|');
    m_scaled.removeIf([&](const auto &entry) {
        return entry.key().startsWith(prefix) && entry.value().width() > largerThan;
    });
    m_scaledImages.removeIf([&](const auto &entry) {
        return entry.key().startsWith(prefix) && entry.value().width() > largerThan;
    });
}

// The card-size copy becomes the cover, so the two share their pixels.
void ArtworkCache::shrink(const QString &key)
{
    setCover(key, artworkFor(key, kCardCover));
    removeScaled(key, kCardCover);
}

void ArtworkCache::shrinkOldCovers()
{
    while (m_fullSizeBytes > kFullSizeBudget && m_fullSize.size() > 1) {
        const QString key = m_fullSize.first();
        shrink(key);
        m_shrunkAtMs.insert(key, QDateTime::currentMSecsSinceEpoch());
        m_requested.remove(key + QLatin1Char('|') + m_urlsByKey.value(key));
    }
}

void ArtworkCache::fetch(const QString &key, const QString &url, const QString &requestKey)
{
    QNetworkRequest request{QUrl(url)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("MusicPlayer/1.0"));
    request.setTransferTimeout(15000);
    request.setRawHeader("Accept", "image/jpeg,image/png,image/*;q=0.8");

    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, requestKey] {
        // Snapshot BEFORE scheduling deletion: never read a reply
        // after deleteLater() has been posted on it.
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto markFailed = [this, key, requestKey] {
            // Allow a later request to retry instead of remembering this URL
            // as permanently requested (with a short cooldown to avoid a
            // repaint-driven retry storm for permanently broken URLs).
            m_requested.remove(requestKey);
            if (m_lastFailureMs.size() > 4000)
                m_lastFailureMs.clear();
            m_lastFailureMs[key] = QDateTime::currentMSecsSinceEpoch();
        };
        const QNetworkReply::NetworkError networkError = reply->error();
        const QString errorString = reply->errorString();
        const QByteArray data = reply->readAll();
        const QString sourceUrl = reply->url().toString();
        reply->deleteLater();
        if (networkError != QNetworkReply::NoError) {
            qInfo() << "Artwork failed:" << errorString << "status" << httpStatus
                    << "for" << key;
            markFailed();
            return;
        }



        // Decode/downscale on the global thread pool (was QtConcurrent,
        // the only reason Qt6::Concurrent was linked). The common
        // paint sizes (track-row covers quantize to 48, media cards
        // to 160) are pre-scaled here too, for the same reason.
        m_decodePool.start(
            [this, data, key, sourceUrl, requestKey, httpStatus]() {
                QImage image;
                if (!image.loadFromData(data))
                    image = QImage();
                else if (image.width() > 512 || image.height() > 512)
                    image = image.scaled(512, 512, Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation);
                QHash<int, QImage> variants;
                if (!image.isNull()) {
                    for (int size : {48, 160}) {
                        if (image.width() > size || image.height() > size)
                            variants.insert(size, squareVariant(image, size));
                    }
                }
                QMetaObject::invokeMethod(
                    this,
                    [this, image, variants, key, sourceUrl, requestKey, httpStatus]() {
                        applyDecodedArtwork(key, sourceUrl, requestKey, httpStatus, image,
                                            variants, true);
                    },
                    Qt::QueuedConnection);
            });
    });
}

QPixmap ArtworkCache::artworkFor(const QString &key, int requestedSize)
{
    const auto it = m_artwork.constFind(key);
    if (it == m_artwork.constEnd())
        return {};
    m_accessCounts[key]++;

    const int size = quantizeCoverSize(qMax(1, requestedSize));
    if (size > kCardCover) {
        if (m_fullSize.removeOne(key)) {
            m_fullSize.append(key);
        } else if (m_shrunkAtMs.contains(key)
                   && QDateTime::currentMSecsSinceEpoch() - m_shrunkAtMs.value(key) > 3000) {
            // The wait keeps large covers from pushing each other out
            // endlessly when more are on screen than fit the budget.
            load(key);
        }
    }

    const QString scaleKey = key + QLatin1Char('|') + QString::number(size);
    const auto cached = m_scaled.constFind(scaleKey);
    if (cached != m_scaled.constEnd())
        return cached.value();

    if (const auto variant = m_scaledImages.constFind(scaleKey);
        variant != m_scaledImages.constEnd()) {
        // Pre-scaled on the decode worker: converting the ready
        // QImage is a plain copy, no smooth scale on the GUI thread.
        QPixmap result = QPixmap::fromImage(variant.value());
        while (m_scaled.size() > 800)
            m_scaled.remove(m_scaled.begin().key());
        m_scaled.insert(scaleKey, result);
        return result;
    }

    const QPixmap source = it.value();
    const QPixmap scaled = source.scaled(size, size, Qt::KeepAspectRatioByExpanding,
                                        Qt::SmoothTransformation);
    QPixmap result(size, size);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap((size - scaled.width()) / 2, (size - scaled.height()) / 2, scaled);
    painter.end();

    // Trim arbitrary entries instead of clear-all: during search
    // sprees the cache crosses 800 constantly, and a full clear made
    // every visible card recompute its scaled pixmap on the GUI
    // thread in the same paint pass (visible stutter).
    while (m_scaled.size() > 800)
        m_scaled.remove(m_scaled.begin().key());
    m_scaled.insert(scaleKey, result);
    return result;
}

QImage ArtworkCache::artworkImageFor(const QString &key) const
{
    const auto it = m_artwork.constFind(key);
    if (it == m_artwork.constEnd())
        return {};
    return it.value().toImage();
}

QString ArtworkCache::diskCacheDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + "/MusicPlayer";
    return base + "/artwork";
}

QString ArtworkCache::diskFilePath(const QString &requestKey) const
{
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(requestKey.toUtf8(), QCryptographicHash::Sha1).toHex());
    return diskCacheDir() + QLatin1Char('/') + hash + QStringLiteral(".png");
}

bool ArtworkCache::loadFromDisk(const QString &key, const QString &url,
                                const QString &requestKey)
{
    const QString path = diskFilePath(requestKey);
    if (!QFileInfo::exists(path))
        return false;
    // Touch for the LRU prune in saveToDisk (hits keep hot covers).
    std::error_code ec;
    std::filesystem::last_write_time(
        path.toStdString(), std::filesystem::file_time_type::clock::now(), ec);
    m_decodePool.start([this, path, key, url, requestKey] {
        QImage image(path);
        QHash<int, QImage> variants;
        if (!image.isNull()) {
            if (image.width() > 512 || image.height() > 512)
                image = image.scaled(512, 512, Qt::KeepAspectRatio,
                                     Qt::SmoothTransformation);
            for (int size : {48, 160}) {
                if (image.width() > size || image.height() > size)
                    variants.insert(size, squareVariant(image, size));
            }
        }
        QMetaObject::invokeMethod(
            this,
            [this, key, url, requestKey, image, variants] {
                if (image.isNull()) {
                    // Corrupt/truncated cache file: drop it and go
                    // to the network instead of caching the failure.
                    QFile::remove(diskFilePath(requestKey));
                    m_requested.remove(requestKey);
                    fetch(key, url, requestKey);
                    return;
                }
                applyDecodedArtwork(key, url, requestKey, 0, image, variants, false);
            },
            Qt::QueuedConnection);
    });
    return true;
}

void ArtworkCache::saveToDisk(const QString &requestKey, const QImage &image)
{
    const QString path = diskFilePath(requestKey);
    m_decodePool.start([path, image] {
        if (image.save(path, "PNG"))
            pruneArtworkCacheDir(diskCacheDir());
    });
}

void ArtworkCache::applyDecodedArtwork(const QString &key, const QString &sourceUrl,
                                       const QString &requestKey, int httpStatus,
                                       const QImage &image,
                                       const QHash<int, QImage> &variants, bool persist)
{
    if (image.isNull()) {
        qInfo() << "Artwork could not be decoded for" << key << "url:" << sourceUrl
                << "status" << httpStatus;
        m_requested.remove(requestKey);
        if (m_lastFailureMs.size() > 4000)
            m_lastFailureMs.clear();
        m_lastFailureMs[key] = QDateTime::currentMSecsSinceEpoch();
        return;
    }
    m_lastFailureMs.remove(key);
    const QPixmap pixmap = QPixmap::fromImage(image);

    const bool isNewKey = !m_artwork.contains(key);
    m_shrunkAtMs.remove(key);
    setCover(key, pixmap);
    m_accessCounts[key]++;
    removeScaled(key, 0);
    for (auto it = variants.constBegin(); it != variants.constEnd(); ++it)
        m_scaledImages.insert(key + QLatin1Char('|') + QString::number(it.key()),
                              it.value());
    while (m_scaledImages.size() > 600)
        m_scaledImages.remove(m_scaledImages.begin().key());
    qDebug() << "Artwork loaded:" << key << sourceUrl;
    const int side = qMin(pixmap.width(), pixmap.height());
    if (side > kCardCover && side <= kBarelyLarger)
        shrink(key);
    shrinkOldCovers();
    emit artworkReady(key);

    if (isNewKey) {
        m_artworkOrder.append(key);
        while (m_artworkOrder.size() > 200) {
            // Evict the least-accessed cover (ties: oldest inserted)
            // so frequently seen artwork stays resident instead of
            // being dropped purely by insertion order.
            int victimIndex = 0;
            int victimAccess = m_accessCounts.value(m_artworkOrder.at(0), 0);
            for (int i = 1; i < m_artworkOrder.size(); ++i) {
                const int access = m_accessCounts.value(m_artworkOrder.at(i), 0);
                if (access < victimAccess) {
                    victimAccess = access;
                    victimIndex = i;
                }
            }
            const QString evict = m_artworkOrder.takeAt(victimIndex);
            m_accessCounts.remove(evict);
            setCover(evict, {});
            m_shrunkAtMs.remove(evict);
            removeScaled(evict, 0);
            for (auto it = m_requested.begin(); it != m_requested.end();) {
                if ((*it).startsWith(evict + QLatin1Char('|')))
                    it = m_requested.erase(it);
                else
                    ++it;
            }
        }
    }

    // Repaint only the widgets that registered interest in this
    // key (previously every widget in the app was updated,
    // causing full-window repaints per arriving cover).
    const auto interested = m_interested.find(key);
    if (interested != m_interested.end()) {
        QList<QPointer<QWidget>> &list = interested.value();
        for (int i = list.size() - 1; i >= 0; --i) {
            if (QWidget *widget = list.at(i))
                widget->update();
            else
                list.removeAt(i);
        }
        if (list.isEmpty())
            m_interested.erase(interested);
    }

    if (persist)
        saveToDisk(requestKey, image);
}

} // namespace moodify

