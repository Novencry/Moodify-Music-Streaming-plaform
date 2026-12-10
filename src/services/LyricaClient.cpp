#include "LyricaClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>



namespace moodify {
namespace {
QString decodeHtmlEntities(QString text) {
    return text.replace(QStringLiteral("&lt;"), QStringLiteral("<"))
        .replace(QStringLiteral("&gt;"), QStringLiteral(">"))
        .replace(QStringLiteral("&quot;"), QStringLiteral("\""))
        .replace(QStringLiteral("&#39;"), QStringLiteral("'"))
        .replace(QStringLiteral("&amp;"), QStringLiteral("&"));
}
QString formatLrcTime(qint64 ms) {
    if (ms < 0) ms = 0;
    const qint64 total = ms / 1000;
    const int mm = int(total / 60);
    const int ss = int(total % 60);
    const int cs = int((ms % 1000) / 10);
    return QStringLiteral("[%1:%2.%3]").arg(mm, 2, 10, QLatin1Char('0'))
        .arg(ss, 2, 10, QLatin1Char('0')).arg(cs, 2, 10, QLatin1Char('0'));
}
}

LyricaClient::LyricaClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_net(network) {}

void LyricaClient::setBaseUrl(const QString &url)
{
    const QString clean = url.trimmed();
    // Clearing the Settings field restores the default instead of
    // permanently breaking Lyrica with an empty base URL.
    m_baseUrl = clean.isEmpty() ? QStringLiteral("http://127.0.0.1:9999") : clean;
}
void LyricaClient::setApiKey(const QString &apiKey) { m_apiKey = apiKey.trimmed(); }
void LyricaClient::setTranslate(bool enabled) { m_translate = enabled; }
void LyricaClient::setRomanize(bool enabled) { m_romanize = enabled; }
void LyricaClient::setTargetLanguage(const QString &language) { m_language = language.trimmed(); }

void LyricaClient::abortCurrentReply()
{
    if (!m_currentReply)
        return;
    QNetworkReply *reply = m_currentReply;
    m_currentReply = nullptr;
    reply->abort();
}

void LyricaClient::fetch(const QString &artist, const QString &title, const QString &album,
                         int durationSec, const QString &videoId) {
    Q_UNUSED(album); Q_UNUSED(videoId);
    if (!m_net) { emit lyricsFailed(artist, title, tr("No network")); return; }
    if (m_baseUrl.isEmpty()) { emit lyricsFailed(artist, title, tr("No Lyrica base URL")); return; }

    const quint64 generation = ++m_generation;
    abortCurrentReply();

    // The key must carry the language mode: toggling translation or
    // romanization has to miss the cache, not replay the originals.
    const QString cacheKey =
        (artist.trimmed() + QLatin1Char('|') + title.trimmed()).toLower()
        + QLatin1Char('|') + (m_translate ? m_language : QStringLiteral("-"))
        + QLatin1Char('|') + (m_romanize ? QStringLiteral("rom") : QStringLiteral("-"));
    if (const auto cached = m_cache.constFind(cacheKey); cached != m_cache.constEnd()) {
        emit lyricsReady(artist, title, cached->lyrics, cached->synced, cached->provider);
        return;
    }

    QUrl url(m_baseUrl);
    QString path = url.path();
    if (path.isEmpty() || path == QStringLiteral("/")) path = QStringLiteral("/lyrics/");
    else if (!path.endsWith(QStringLiteral("/lyrics/")) && !path.endsWith(QStringLiteral("/lyrics"))) path += QStringLiteral("/lyrics/");
    url.setPath(path);

    QUrlQuery q;
    q.addQueryItem(QStringLiteral("artist"), artist);
    q.addQueryItem(QStringLiteral("song"), title);
    q.addQueryItem(QStringLiteral("timestamps"), QStringLiteral("true"));
    q.addQueryItem(QStringLiteral("word"), QStringLiteral("true"));
    q.addQueryItem(QStringLiteral("syllabus"), QStringLiteral("true"));
    if (durationSec > 0) q.addQueryItem(QStringLiteral("duration"), QString::number(durationSec));
    if (m_translate) { q.addQueryItem(QStringLiteral("translate"), QStringLiteral("true")); q.addQueryItem(QStringLiteral("language"), m_language); }
    if (m_romanize) q.addQueryItem(QStringLiteral("romanize"), QStringLiteral("true"));
    if (!m_apiKey.isEmpty()) q.addQueryItem(QStringLiteral("api_key"), m_apiKey);
    url.setQuery(q);

    QNetworkRequest req(url);
    req.setTransferTimeout(12000);
    if (!m_apiKey.isEmpty()) req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_apiKey).toUtf8());
    QNetworkReply *reply = m_net->get(req);
    m_currentReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, artist, title, generation, cacheKey]() {
        reply->deleteLater();
        if (m_currentReply == reply)
            m_currentReply = nullptr;
        if (generation != m_generation)
            return;
        if (reply->error() != QNetworkReply::NoError) { emit lyricsFailed(artist, title, reply->errorString()); return; }
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonObject root = doc.object();
        if (root.value(QStringLiteral("status")).toString() != QStringLiteral("success")) {
            emit lyricsFailed(artist, title, root.value(QStringLiteral("message")).toString(tr("Lyrica error"))); return;
        }
        const QJsonObject data = root.value(QStringLiteral("data")).toObject();
        const bool synced = data.value(QStringLiteral("hasTimestamps")).toBool()
            || data.value(QStringLiteral("sync_level")).toString() != QStringLiteral("none");
        const QJsonArray timed = data.value(QStringLiteral("timed_lyrics")).toArray();
        QString lyrics;
        if (!timed.isEmpty()) {
            for (const QJsonValue &v : timed) {
                const QJsonObject line = v.toObject();
                const qint64 start = line.value(QStringLiteral("start_time")).toVariant().toLongLong();
                QString text = line.value(QStringLiteral("text")).toString();
                if (text.isEmpty()) {
                    QStringList words;
                    for (const QJsonValue &w : line.value(QStringLiteral("words")).toArray())
                        words << w.toObject().value(QStringLiteral("word")).toString();
                    text = words.join(QStringLiteral(" "));
                }
                text = decodeHtmlEntities(text);
                if (synced) lyrics += formatLrcTime(start);
                lyrics += text + QStringLiteral("\n");
            }
        } else {
            lyrics = decodeHtmlEntities(data.value(QStringLiteral("lyrics")).toString());
        }
        if (lyrics.trimmed().isEmpty()) emit lyricsFailed(artist, title, tr("No lyrics"));
        else {
            const QString provider = data.value(QStringLiteral("source")).toString(QStringLiteral("lyrica"));
            if (m_cache.size() > 64)
                m_cache.clear();
            m_cache.insert(cacheKey, {lyrics.trimmed(), synced, provider});
            emit lyricsReady(artist, title, lyrics.trimmed(), synced, provider);
        }
    });
}

} // namespace moodify

