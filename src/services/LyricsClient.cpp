#include "LyricsClient.h"

#ifdef MOODIFY_ARCH_MODULES
#include "ArchModuleManager.h"
#endif

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>
#include <QUrlQuery>

#include <cmath>



namespace moodify {
namespace {

const QString kUserAgent = QStringLiteral("MusicPlayer/0.2 (https://github.com/MusicPlayer)");

QString cleanTitleForLyrics(QString title) {
    static const QRegularExpression noiseRe(
        QStringLiteral(R"(\s*[\(\[]\s*(?:official(?:\s+music)?\s*(?:video|audio)|music\s*video|official\s*video|mv|lyrics?|lyric\s+video|audio|visualizer|hd|hq|4k|explicit|remastered(?:\s+\d+)?|live[^)\]]*|cover(?:\s+by\s+[^)\]]*)?|remix|acoustic|karaoke|instrumental|nightcore|sped\s*up|slowed[^)\]]*|lo-?fi|8d|topic|performance\s*video)\s*[\)\]])"),
        QRegularExpression::CaseInsensitiveOption);
    title.remove(noiseRe);

    static const QRegularExpression featRe(
        QStringLiteral(R"(\s*[\(\[]\s*(?:feat\.?|ft\.?|featuring)\s+[^)\]]+[\)\]])"),
        QRegularExpression::CaseInsensitiveOption);
    title.remove(featRe);

    const int pipeIdx = title.indexOf(QStringLiteral(" | "));
    if (pipeIdx > 0)
        title = title.left(pipeIdx);

    return title.simplified();
}

QString cleanArtistForLyrics(QString artist) {
    if (artist.endsWith(QStringLiteral(" - Topic")))
        artist.chop(8);
    static const QRegularExpression vevoRe(QStringLiteral(R"(VEVO$)"),
                                           QRegularExpression::CaseInsensitiveOption);
    artist.remove(vevoRe);
    const int comma = artist.indexOf(QLatin1Char(','));
    if (comma > 0)
        artist = artist.left(comma);
    return artist.simplified();
}

void splitCombinedTitle(QString &artist, QString &title) {
    const int sep = title.indexOf(QStringLiteral(" - "));
    if (sep <= 0)
        return;
    const QString left = title.left(sep).trimmed();
    const QString right = title.mid(sep + 3).trimmed();
    if (left.isEmpty() || right.isEmpty())
        return;

    if (artist.isEmpty() || !artist.contains(left, Qt::CaseInsensitive)) {
        artist = left;
        title = right;
    } else if (artist.compare(left, Qt::CaseInsensitive) == 0) {
        title = right;
    }
}

bool extractLrclibJson(const QJsonObject &obj, QString &outText, bool &outSynced) {
    const QString synced = obj.value(QStringLiteral("syncedLyrics")).toString().trimmed();
    if (!synced.isEmpty()) {
        outText = synced;
        outSynced = true;
        return true;
    }
    const QString plain = obj.value(QStringLiteral("plainLyrics")).toString().trimmed();
    if (!plain.isEmpty()) {
        outText = plain;
        outSynced = false;
        return true;
    }
    return false;
}

bool isTimestampedLrc(const QString &text) {
    static const QRegularExpression re(QStringLiteral(R"(\[\d{1,2}:\d{2}(?:\.\d+)?\])"));
    return re.match(text).hasMatch();
}

}

LyricsClient::LyricsClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_net(network) {
    qRegisterMetaType<LyricsClient::Format>("LyricsClient::Format");
}

QStringList LyricsClient::allProviders() {
    return {
        QStringLiteral("lrclib"),
        QStringLiteral("simpmusic"),
        QStringLiteral("betterlyrics"),
        QStringLiteral("unison"),
        QStringLiteral("paxsenix"),
        QStringLiteral("binimum"),
        QStringLiteral("lrcred"),
        QStringLiteral("kugou"),
        QStringLiteral("megalobiz"),
    };
}

bool LyricsClient::isProviderEnabled(const QString &providerId) {
    QSettings settings;
    return settings.value(QStringLiteral("lyrics/provider/%1").arg(providerId), true).toBool();
}

void LyricsClient::setProviderEnabled(const QString &providerId, bool enabled) {
    QSettings settings;
    settings.setValue(QStringLiteral("lyrics/provider/%1").arg(providerId), enabled);
}

LyricsClient::Format LyricsClient::detectFormat(const QString &text) {
    if (text.contains(QStringLiteral("<tt"), Qt::CaseInsensitive)
        && text.contains(QStringLiteral("<p"), Qt::CaseInsensitive)) {
        return Format::Ttml;
    }
    if (isTimestampedLrc(text))
        return Format::Lrc;
    return Format::Plain;
}

QNetworkReply *LyricsClient::trackReply(QNetworkReply *reply)
{
    abortCurrentReply();
    m_currentReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (m_currentReply == reply)
            m_currentReply = nullptr;
    });
    return reply;
}

void LyricsClient::abortCurrentReply()
{
    if (!m_currentReply)
        return;
    QNetworkReply *reply = m_currentReply;
    m_currentReply = nullptr;
    reply->abort();
}

void LyricsClient::cancel() {
    ++m_generation;
    abortCurrentReply();
}

void LyricsClient::fetch(const Track &track) {
    fetch(track.artist, track.title, track.album, track.durationSec,
          track.source == TrackSource::YouTube ? track.id : QString());
}

void LyricsClient::fetch(const QString &artist, const QString &title, const QString &album,
                         int durationSec, const QString &videoId) {
    Query q;
    q.gen = ++m_generation;
    q.rawArtist = artist;
    q.rawTitle = title;
    q.artist = cleanArtistForLyrics(artist);
    q.title = cleanTitleForLyrics(title);
    splitCombinedTitle(q.artist, q.title);
    q.album = album.trimmed();
    q.videoId = videoId;
    q.durationSec = durationSec;

    if (!m_net || q.title.isEmpty()) {
        emit lyricsFailed(artist, title, tr("Missing track title."));
        return;
    }

    abortCurrentReply();

    // Repeat/reopen of an already-fetched track: serve from cache
    // instead of re-running the provider waterfall.
    if (const auto cached = m_cache.constFind(cacheKeyFor(q.artist, q.title));
        cached != m_cache.constEnd()) {
        emit lyricsReady(artist, title, cached->text, cached->format, cached->provider);
        return;
    }

#ifdef MOODIFY_ARCH_MODULES
    if (m_modules) {
        Track t;
        t.id = videoId;
        t.title = q.title;
        t.artist = q.artist;
        t.album = q.album;
        t.durationSec = durationSec;
        QString archLyrics;
        QString archProvider;
        if (m_modules->getLyrics(t, archLyrics, archProvider) && !archLyrics.isEmpty()) {
            acceptLyrics(q, artist, title, archLyrics, detectFormat(archLyrics), archProvider, 0);
            return;
        }
    }
#endif

    runStep(q, 0);
}

void LyricsClient::acceptLyrics(const Query &q, const QString &artist, const QString &title,
                                const QString &text, Format format, const QString &provider,
                                int nextStep) {
    if (q.gen != m_generation)
        return;
    if (format == Format::Lrc || format == Format::Ttml) {
        m_fallbackPlain = {};
        if (m_cache.size() > 64)
            m_cache.clear();
        m_cache.insert(cacheKeyFor(q.artist, q.title), {text, format, provider});
        emit lyricsReady(artist, title, text, format, provider);
        return;
    }
    if (m_fallbackPlain.text.isEmpty() || m_fallbackPlain.gen != q.gen)
        m_fallbackPlain = {artist, title, text, format, provider, q.gen};
    runStep(q, nextStep);
}

void LyricsClient::runStep(const Query &q, int stepIndex) {
    if (q.gen != m_generation)
        return;

    const QStringList providers = allProviders();
    for (int i = stepIndex; i < providers.size(); ++i) {
        const QString &p = providers.at(i);
        if (!isProviderEnabled(p))
            continue;
        if (p == QStringLiteral("lrclib")) {
            tryLrclib(q, i + 1);
            return;
        }
        if (p == QStringLiteral("simpmusic")) {
            trySimpMusic(q, i + 1);
            return;
        }
        if (p == QStringLiteral("betterlyrics")) {
            tryBetterLyrics(q, i + 1);
            return;
        }
        if (p == QStringLiteral("unison")) {
            tryUnison(q, i + 1);
            return;
        }
        if (p == QStringLiteral("paxsenix")) {
            tryPaxsenix(q, i + 1);
            return;
        }
        if (p == QStringLiteral("binimum")) {
            tryBinimum(q, i + 1);
            return;
        }
        if (p == QStringLiteral("lrcred")) {
            tryLrcRed(q, i + 1);
            return;
        }
        if (p == QStringLiteral("kugou")) {
            tryKuGou(q, i + 1);
            return;
        }
        if (p == QStringLiteral("megalobiz")) {
            tryMegalobiz(q, i + 1);
            return;
        }
    }

    if (!m_fallbackPlain.text.isEmpty() && m_fallbackPlain.gen == q.gen) {
        const FallbackPlain fallback = m_fallbackPlain;
        m_fallbackPlain = {};
        if (m_cache.size() > 64)
            m_cache.clear();
        m_cache.insert(cacheKeyFor(q.artist, q.title),
                       {fallback.text, fallback.format, fallback.provider});
        emit lyricsReady(fallback.artist, fallback.title, fallback.text,
                         fallback.format, fallback.provider);
        return;
    }

    emit lyricsFailed(q.rawArtist, q.rawTitle, tr("No lyrics found across enabled providers."));
}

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
                    int score = synced ? 100 : 10;
                    if (q.durationSec > 0) {
                        const int d = obj.value(QStringLiteral("duration")).toInt();
                        if (d > 0)
                            score -= qMin(40, std::abs(d - q.durationSec));
                    }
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

void LyricsClient::tryBinimum(const Query &q, int nextStep) {
    QUrl url(QStringLiteral("https://lyrics-api.binimum.org/getLyrics"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("title"), q.title);
    if (!q.artist.isEmpty())
        params.addQueryItem(QStringLiteral("artist"), q.artist);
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
            const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
            const QString ttml = obj.value(QStringLiteral("ttml")).toString().trimmed();
            const QString lrc = obj.value(QStringLiteral("lyrics")).toString().trimmed();
            const QString picked = !ttml.isEmpty() ? ttml : lrc;
            if (!picked.isEmpty()) {
                acceptLyrics(q, q.rawArtist, q.rawTitle, picked, detectFormat(picked),
                                 QStringLiteral("Binimum"), nextStep);
                return;
            }
        }
        runStep(q, nextStep);
    });
}

void LyricsClient::tryLrcRed(const Query &q, int nextStep) {
    QUrl url(QStringLiteral("https://lrc.red/search.json"));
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
            if (!arr.isEmpty()) {
                const QString isrc = arr.first().toObject().value(QStringLiteral("isrc")).toString();
                if (!isrc.isEmpty()) {
                    QNetworkRequest ttmlReq(
                        QUrl(QStringLiteral("https://lrc.red/s/%1.ttml").arg(isrc)));
                    ttmlReq.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
                    ttmlReq.setTransferTimeout(12000);
                    QNetworkReply *tReply = trackReply(m_net->get(ttmlReq));
                    connect(tReply, &QNetworkReply::finished, this,
                            [this, tReply, q, nextStep]() {
                                tReply->deleteLater();
                                if (q.gen != m_generation)
                                    return;
                                if (tReply->error() == QNetworkReply::NoError) {
                                    const QString body =
                                        QString::fromUtf8(tReply->readAll()).trimmed();
                                    if (!body.isEmpty()) {
                                        acceptLyrics(q, q.rawArtist, q.rawTitle, body,
                                                         detectFormat(body),
                                                         QStringLiteral("lrc.red"), nextStep);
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

void LyricsClient::tryKuGou(const Query &q, int nextStep) {
    QUrl searchUrl(QStringLiteral("https://mobileservice.kugou.com/api/v3/search/song"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    params.addQueryItem(QStringLiteral("keyword"),
                        (q.artist + QLatin1Char(' ') + q.title).trimmed());
    params.addQueryItem(QStringLiteral("page"), QStringLiteral("1"));
    params.addQueryItem(QStringLiteral("pagesize"), QStringLiteral("5"));
    searchUrl.setQuery(params);

    QNetworkRequest req(searchUrl);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(12000);
    QNetworkReply *reply = trackReply(m_net->get(req));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep]() {
        reply->deleteLater();
        if (q.gen != m_generation)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            runStep(q, nextStep);
            return;
        }
        const QJsonArray info = QJsonDocument::fromJson(reply->readAll())
                                    .object()
                                    .value(QStringLiteral("data"))
                                    .toObject()
                                    .value(QStringLiteral("info"))
                                    .toArray();
        QString hash;
        int durMs = q.durationSec * 1000;
        if (!info.isEmpty()) {
            const QJsonObject first = info.first().toObject();
            hash = first.value(QStringLiteral("hash")).toString();
            if (durMs <= 0)
                durMs = first.value(QStringLiteral("duration")).toInt() * 1000;
        }
        if (hash.isEmpty()) {
            runStep(q, nextStep);
            return;
        }

        QUrl krcSearch(QStringLiteral("https://krcs.kugou.com/search"));
        QUrlQuery kp;
        kp.addQueryItem(QStringLiteral("ver"), QStringLiteral("1"));
        kp.addQueryItem(QStringLiteral("man"), QStringLiteral("yes"));
        kp.addQueryItem(QStringLiteral("client"), QStringLiteral("mobi"));
        kp.addQueryItem(QStringLiteral("hash"), hash);
        if (durMs > 0)
            kp.addQueryItem(QStringLiteral("duration"), QString::number(durMs));
        krcSearch.setQuery(kp);

        QNetworkRequest kReq(krcSearch);
        kReq.setTransferTimeout(12000);
        QNetworkReply *kReply = trackReply(m_net->get(kReq));
        connect(kReply, &QNetworkReply::finished, this, [this, kReply, q, nextStep]() {
            kReply->deleteLater();
            if (q.gen != m_generation)
                return;
            if (kReply->error() != QNetworkReply::NoError) {
                runStep(q, nextStep);
                return;
            }
            const QJsonArray cands = QJsonDocument::fromJson(kReply->readAll())
                                         .object()
                                         .value(QStringLiteral("candidates"))
                                         .toArray();
            if (cands.isEmpty()) {
                runStep(q, nextStep);
                return;
            }
            const QJsonObject cand = cands.first().toObject();
            const QString id = cand.value(QStringLiteral("id")).toString();
            const QString accesskey = cand.value(QStringLiteral("accesskey")).toString();
            if (id.isEmpty() || accesskey.isEmpty()) {
                runStep(q, nextStep);
                return;
            }

            QUrl dlUrl(QStringLiteral("https://krcs.kugou.com/download"));
            QUrlQuery dp;
            dp.addQueryItem(QStringLiteral("ver"), QStringLiteral("1"));
            dp.addQueryItem(QStringLiteral("man"), QStringLiteral("yes"));
            dp.addQueryItem(QStringLiteral("client"), QStringLiteral("mobi"));
            dp.addQueryItem(QStringLiteral("fmt"), QStringLiteral("lrc"));
            dp.addQueryItem(QStringLiteral("id"), id);
            dp.addQueryItem(QStringLiteral("accesskey"), accesskey);
            dlUrl.setQuery(dp);

            QNetworkRequest dlReq(dlUrl);
            dlReq.setTransferTimeout(12000);
            QNetworkReply *dlReply = trackReply(m_net->get(dlReq));
            connect(dlReply, &QNetworkReply::finished, this, [this, dlReply, q, nextStep]() {
                dlReply->deleteLater();
                if (q.gen != m_generation)
                    return;
                if (dlReply->error() == QNetworkReply::NoError) {
                    const QJsonObject dobj = QJsonDocument::fromJson(dlReply->readAll()).object();
                    const QByteArray b64 = dobj.value(QStringLiteral("content")).toString().toUtf8();
                    const QString decoded = QString::fromUtf8(QByteArray::fromBase64(b64)).trimmed();
                    if (!decoded.isEmpty()) {
                        acceptLyrics(q, q.rawArtist, q.rawTitle, decoded, detectFormat(decoded),
                                         QStringLiteral("KuGou"), nextStep);
                        return;
                    }
                }
                runStep(q, nextStep);
            });
        });
    });
}

void LyricsClient::tryMegalobiz(const Query &q, int nextStep) {
    QUrl url(QStringLiteral("https://www.megalobiz.com/search/all"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("qry"),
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
            const QString html = QString::fromUtf8(reply->readAll());
            static const QRegularExpression hrefRe(
                QStringLiteral(R"(href=\"(/lrc/maker/[^\"]+)\")"));
            const QRegularExpressionMatch m = hrefRe.match(html);
            if (m.hasMatch()) {
                QNetworkRequest pageReq(QUrl(QStringLiteral("https://www.megalobiz.com")
                                             + m.captured(1)));
                pageReq.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
                pageReq.setTransferTimeout(12000);
                QNetworkReply *pReply = trackReply(m_net->get(pageReq));
                connect(pReply, &QNetworkReply::finished, this, [this, pReply, q, nextStep]() {
                    pReply->deleteLater();
                    if (q.gen != m_generation)
                        return;
                    if (pReply->error() == QNetworkReply::NoError) {
                        const QString page = QString::fromUtf8(pReply->readAll());
                        static const QRegularExpression spanRe(
                            QStringLiteral(R"(<span id=\"lrc_\d+_lyrics\"[^>]*>(.*?)</span>)"),
                            QRegularExpression::DotMatchesEverythingOption);
                        const QRegularExpressionMatch lm = spanRe.match(page);
                        if (lm.hasMatch()) {
                            QString lrc = lm.captured(1);
                            lrc.replace(QStringLiteral("<br>"), QStringLiteral("\n"));
                            lrc.replace(QStringLiteral("<br/>"), QStringLiteral("\n"));
                            lrc.replace(QStringLiteral("<br />"), QStringLiteral("\n"));
                            lrc = lrc.trimmed();
                            if (!lrc.isEmpty()) {
                                acceptLyrics(q, q.rawArtist, q.rawTitle, lrc, detectFormat(lrc),
                                                 QStringLiteral("Megalobiz"), nextStep);
                                return;
                            }
                        }
                    }
                    runStep(q, nextStep);
                });
                return;
            }
        }
        runStep(q, nextStep);
    });
}

} // namespace moodify

