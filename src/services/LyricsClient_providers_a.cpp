#include "LyricsClient.h"
#include "LyricsClient_p.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {

using namespace detail;

void LyricsClient::tryLrclib(const Query &q, int nextStep) {
    auto searchFallback = [this, q, nextStep]() {
        QUrl url(QStringLiteral("https://lrclib.net/api/search"));
        QUrlQuery params;
        if (!q.artist.isEmpty()) {
            params.addQueryItem(QStringLiteral("track_name"), q.title);
            params.addQueryItem(QStringLiteral("artist_name"), q.artist);
        } else {
            params.addQueryItem(QStringLiteral("q"), q.title);
        }
        url.setQuery(params);

        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
        req.setTransferTimeout(12000);
        QNetworkReply *reply = trackReply(m_net->get(req));
        connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep]() {
            reply->deleteLater();
            if (q.gen != m_generation)
                return;

            if (reply->error() == QNetworkReply::NoError) {
                const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
                QString bestText;
                bool bestSynced = false;
                int bestScore = -1;
                for (const QJsonValue &val : arr) {
                    const QJsonObject obj = val.toObject();
                    QString text;
                    bool synced = false;
                    if (!extractLrclibJson(obj, text, synced))
                        continue;
                    // Precise match: normalized title/artist identity
                    // first, duration second, synced only a tiebreak.
                    // Candidates that are not plausibly this song are
                    // skipped entirely (previously a synced wrong song
                    // beat an exact plain match on the +100 bonus).
                    const QString candArtist = obj.value(QStringLiteral("artistName")).toString();
                    const QString candTitle = obj.value(QStringLiteral("trackName")).toString();
                    const int candDuration = obj.value(QStringLiteral("duration")).toInt();
                    if (!isPlausibleMatch(q.artist, q.title, candArtist, candTitle,
                                          q.durationSec, candDuration, synced))
                        continue;
                    const int score = matchScore(q.artist, q.title, candArtist, candTitle,
                                                 q.durationSec, candDuration, synced);
                    if (score > bestScore) {
                        bestScore = score;
                        bestText = text;
                        bestSynced = synced;
                    }
                }
                if (!bestText.isEmpty()) {
                    acceptLyrics(q, q.rawArtist, q.rawTitle, bestText,
                                     bestSynced ? Format::Lrc : Format::Plain,
                                     QStringLiteral("LRCLIB"), nextStep);
                    return;
                }
            }
            runStep(q, nextStep);
        });
    };

    if (q.artist.isEmpty() || q.durationSec <= 0) {
        searchFallback();
        return;
    }

    QUrl url(QStringLiteral("https://lrclib.net/api/get"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("artist_name"), q.artist);
    params.addQueryItem(QStringLiteral("track_name"), q.title);
    if (!q.album.isEmpty())
        params.addQueryItem(QStringLiteral("album_name"), q.album);
    params.addQueryItem(QStringLiteral("duration"), QString::number(q.durationSec));
    url.setQuery(params);

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(12000);
    QNetworkReply *reply = trackReply(m_net->get(req));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep, searchFallback]() {
        reply->deleteLater();
        if (q.gen != m_generation)
            return;
        if (reply->error() == QNetworkReply::NoError) {
            QString text;
            bool synced = false;
            if (extractLrclibJson(QJsonDocument::fromJson(reply->readAll()).object(), text, synced)) {
                acceptLyrics(q, q.rawArtist, q.rawTitle, text,
                                 synced ? Format::Lrc : Format::Plain,
                                 QStringLiteral("LRCLIB"), nextStep);
                return;
            }
        }
        searchFallback();
    });
}

namespace {

// Path-segment percent-encoding for lyrics.ovh's /v1/{artist}/{title}
// route: keep only RFC 3986 unreserved bytes, encode the rest of the
// UTF-8 form (spaces, slashes, diacritics) as %XX.
QString encodePathSegment(const QString &segment)
{
    const QByteArray utf8 = segment.toUtf8();
    QString out;
    out.reserve(utf8.size());
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (const unsigned char ch : utf8) {
        const bool unreserved = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
            || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.' || ch == '_' || ch == '~';
        if (unreserved) {
            out.append(QChar::fromLatin1(static_cast<char>(ch)));
        } else {
            out.append(QLatin1Char('%'));
            out.append(QLatin1Char(kHex[ch >> 4]));
            out.append(QLatin1Char(kHex[ch & 0xF]));
        }
    }
    return out;
}

} // namespace

void LyricsClient::tryLyricsOvh(const Query &q, int nextStep) {
    if (q.artist.isEmpty() || q.title.isEmpty()) {
        runStep(q, nextStep);
        return;
    }
    // https://lyrics.ovh: GET /v1/{artist}/{title} -> {"lyrics": "..."}
    // (404 with an error body when unknown). Plain text only, so a hit
    // lands in the race fallback and never beats a synced provider.
    const QUrl url(QStringLiteral("https://api.lyrics.ovh/v1/%1/%2")
                       .arg(encodePathSegment(q.artist), encodePathSegment(q.title)));
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(12000);
    QNetworkReply *reply = trackReply(m_net->get(req));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep]() {
        reply->deleteLater();
        if (q.gen != m_generation)
            return;
        if (reply->error() == QNetworkReply::NoError) {
            const QString text = QJsonDocument::fromJson(reply->readAll())
                                     .object()
                                     .value(QStringLiteral("lyrics"))
                                     .toString()
                                     .trimmed();
            if (!text.isEmpty()) {
                acceptLyrics(q, q.rawArtist, q.rawTitle, text, Format::Plain,
                             QStringLiteral("Lyrics.ovh"), nextStep);
                return;
            }
        }
        runStep(q, nextStep);
    });
}

void LyricsClient::trySimpMusic(const Query &q, int nextStep) {
    QUrl url;
    if (!q.videoId.isEmpty()) {
        url = QUrl(QStringLiteral("https://api-lyrics.simpmusic.org/v1/") + q.videoId);
    } else {
        url = QUrl(QStringLiteral("https://api-lyrics.simpmusic.org/v1/search"));
        QUrlQuery params;
        params.addQueryItem(QStringLiteral("q"),
                            (q.artist + QLatin1Char(' ') + q.title).trimmed());
        url.setQuery(params);
    }

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(12000);
    QNetworkReply *reply = trackReply(m_net->get(req));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep]() {
        reply->deleteLater();
        if (q.gen != m_generation)
            return;

        if (reply->error() == QNetworkReply::NoError) {
            const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
            const QJsonArray data = root.value(QStringLiteral("data")).toArray();
            for (const QJsonValue &val : data) {
                const QJsonObject obj = val.toObject();
                const QString synced = obj.value(QStringLiteral("syncedLyrics")).toString().trimmed();
                const QString plain = obj.value(QStringLiteral("plainLyrics")).toString().trimmed();
                const QString rich = obj.value(QStringLiteral("richSyncLyrics")).toString().trimmed();
                const QString picked = !rich.isEmpty() ? rich : (!synced.isEmpty() ? synced : plain);
                if (!picked.isEmpty()) {
                    acceptLyrics(q, q.rawArtist, q.rawTitle, picked, detectFormat(picked),
                                     QStringLiteral("SimpMusic"), nextStep);
                    return;
                }
            }
        }
        runStep(q, nextStep);
    });
}

void LyricsClient::tryBetterLyrics(const Query &q, int nextStep) {
    if (q.artist.isEmpty()) {
        runStep(q, nextStep);
        return;
    }
    QUrl url(QStringLiteral("https://lyrics-api.boidu.dev/getLyrics"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("s"), q.title);
    params.addQueryItem(QStringLiteral("a"), q.artist);
    if (!q.album.isEmpty())
        params.addQueryItem(QStringLiteral("al"), q.album);
    if (q.durationSec > 0)
        params.addQueryItem(QStringLiteral("d"), QString::number(q.durationSec));
    url.setQuery(params);

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(12000);
    QNetworkReply *reply = trackReply(m_net->get(req));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep]() {
        reply->deleteLater();
        if (q.gen != m_generation)
            return;
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
            const QString ttml = obj.value(QStringLiteral("ttml")).toString().trimmed();
            const QString lrc = obj.value(QStringLiteral("lyrics")).toString().trimmed();
            const QString picked = !ttml.isEmpty() ? ttml : lrc;
            if (!picked.isEmpty()) {
                acceptLyrics(q, q.rawArtist, q.rawTitle, picked, detectFormat(picked),
                                 QStringLiteral("BetterLyrics"), nextStep);
                return;
            }
        }
        runStep(q, nextStep);
    });
}

void LyricsClient::tryUnison(const Query &q, int nextStep) {
    QUrl url(QStringLiteral("https://unison.betterlyrics.org/lyrics"));
    QUrlQuery params;
    if (!q.videoId.isEmpty())
        params.addQueryItem(QStringLiteral("v"), q.videoId);
    if (!q.artist.isEmpty())
        params.addQueryItem(QStringLiteral("artist"), q.artist);
    params.addQueryItem(QStringLiteral("song"), q.title);
    if (!q.album.isEmpty())
        params.addQueryItem(QStringLiteral("album"), q.album);
    if (q.durationSec > 0)
        params.addQueryItem(QStringLiteral("duration"), QString::number(q.durationSec));
    url.setQuery(params);

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(12000);
    QNetworkReply *reply = trackReply(m_net->get(req));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep]() {
        reply->deleteLater();
        if (q.gen != m_generation)
            return;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray raw = reply->readAll();
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            QString picked;
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                picked = obj.value(QStringLiteral("ttml")).toString().trimmed();
                if (picked.isEmpty())
                    picked = obj.value(QStringLiteral("lyrics")).toString().trimmed();
            } else {
                const QString txt = QString::fromUtf8(raw).trimmed();
                if (txt.startsWith(QLatin1Char('<')) || isTimestampedLrc(txt))
                    picked = txt;
            }
            if (!picked.isEmpty()) {
                acceptLyrics(q, q.rawArtist, q.rawTitle, picked, detectFormat(picked),
                                 QStringLiteral("Unison"), nextStep);
                return;
            }
        }
        runStep(q, nextStep);
    });
}

void LyricsClient::tryPaxsenix(const Query &q, int nextStep) {
    QUrl url(QStringLiteral("https://lyrics.paxsenix.org/lyrics/search"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("q"),
                        (q.artist + QLatin1Char(' ') + q.title).trimmed());
    url.setQuery(params);

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(12000);
    QNetworkReply *reply = trackReply(m_net->get(req));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep]() {
        reply->deleteLater();
        if (q.gen != m_generation)
            return;
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            const QJsonArray arr = doc.isArray()
                                       ? doc.array()
                                       : doc.object().value(QStringLiteral("results")).toArray();
            for (const QJsonValue &val : arr) {
                const QJsonObject obj = val.toObject();
                const QString lrc = obj.value(QStringLiteral("lyrics")).toString().trimmed();
                if (!lrc.isEmpty()) {
                    acceptLyrics(q, q.rawArtist, q.rawTitle, lrc, detectFormat(lrc),
                                     QStringLiteral("Paxsenix"), nextStep);
                    return;
                }
                const QString id = obj.value(QStringLiteral("id")).toString();
                if (!id.isEmpty()) {
                    QUrl fetchUrl(QStringLiteral("https://lyrics.paxsenix.org/lyrics/applemusic"));
                    QUrlQuery fp;
                    fp.addQueryItem(QStringLiteral("id"), id);
                    fetchUrl.setQuery(fp);
                    QNetworkRequest freq(fetchUrl);
                    freq.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
                    freq.setTransferTimeout(12000);
                    QNetworkReply *freply = trackReply(m_net->get(freq));
                    connect(freply, &QNetworkReply::finished, this,
                            [this, freply, q, nextStep]() {
                                freply->deleteLater();
                                if (q.gen != m_generation)
                                    return;
                                if (freply->error() == QNetworkReply::NoError) {
                                    const QJsonObject fobj =
                                        QJsonDocument::fromJson(freply->readAll()).object();
                                    const QString ttml =
                                        fobj.value(QStringLiteral("ttml")).toString().trimmed();
                                    const QString lrc =
                                        fobj.value(QStringLiteral("lyrics")).toString().trimmed();
                                    const QString picked = !ttml.isEmpty() ? ttml : lrc;
                                    if (!picked.isEmpty()) {
                                        acceptLyrics(q, q.rawArtist, q.rawTitle, picked,
                                                         detectFormat(picked),
                                                         QStringLiteral("Paxsenix"), nextStep);
                                        return;
                                    }
                                }
                                runStep(q, nextStep);
                            });
                    return;
                }
            }
        }
        runStep(q, nextStep);
    });
}

} // namespace moodify