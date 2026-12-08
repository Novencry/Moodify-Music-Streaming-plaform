#include "ArtworkCache.h"

#include <QApplication>
#include <QDateTime>
#include <QMetaObject>
#include <QThreadPool>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QRegularExpression>
#include <QWidget>



namespace moodify {
namespace {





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
    return track.album.isEmpty() ? track.title : track.album;
}

void ArtworkCache::requestArtwork(const Track &track)
{
    requestArtwork(keyFor(track), track.artworkUrl);
}

void ArtworkCache::requestArtwork(const QString &key, const QString &url)
{
    if (key.isEmpty() || url.isEmpty() || m_artwork.contains(key))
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
    fetch(key, normalized, requestKey);
}

void ArtworkCache::ensureArtwork(const QString &key)
{
    if (key.isEmpty() || m_artwork.contains(key))
        return;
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
    fetch(key, url, requestKey);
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
        reply->deleteLater();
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
        if (reply->error() != QNetworkReply::NoError) {
            qInfo() << "Artwork failed:" << reply->errorString() << "status" << httpStatus
                    << "for" << key;
            markFailed();
            return;
        }
        const QByteArray data = reply->readAll();
        const QString sourceUrl = reply->url().toString();



        // Decode/downscale on the global thread pool (was QtConcurrent,
        // the only reason Qt6::Concurrent was linked).
        QThreadPool::globalInstance()->start(
            [this, data, key, sourceUrl, requestKey, httpStatus]() {
                QImage image;
                if (!image.loadFromData(data))
                    image = QImage();
                else if (image.width() > 512 || image.height() > 512)
                    image = image.scaled(512, 512, Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation);
                QMetaObject::invokeMethod(
                    this,
                    [this, image, key, sourceUrl, requestKey, httpStatus]() {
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
            m_artwork.insert(key, pixmap);

            for (auto it = m_scaled.begin(); it != m_scaled.end();) {
                if (it.key().startsWith(key + QLatin1Char('|')))
                    it = m_scaled.erase(it);
                else
                    ++it;
            }
            qDebug() << "Artwork loaded:" << key << sourceUrl;
            emit artworkReady(key);

            if (isNewKey) {
                m_artworkOrder.append(key);
                while (m_artworkOrder.size() > 200) {
                    const QString evict = m_artworkOrder.takeFirst();
                    m_artwork.remove(evict);
                    for (auto it = m_scaled.begin(); it != m_scaled.end();) {
                        if (it.key().startsWith(evict + QLatin1Char('|')))
                            it = m_scaled.erase(it);
                        else
                            ++it;
                    }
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

    const int size = quantizeCoverSize(qMax(1, requestedSize));

    const QString scaleKey = key + QLatin1Char('|') + QString::number(size);
    const auto cached = m_scaled.constFind(scaleKey);
    if (cached != m_scaled.constEnd())
        return cached.value();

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

} // namespace moodify

