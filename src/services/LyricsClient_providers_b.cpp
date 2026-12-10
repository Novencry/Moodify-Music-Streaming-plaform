#include "LyricsClient.h"
#include "LyricsClient_p.h"

#include "YtDlp.h"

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
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QUrlQuery>

#include <functional>
#include <memory>

namespace moodify {

using namespace detail;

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
            // Pick the candidate that actually matches this song
            // (title/artist/duration), not unconditionally the first
            // search hit.
            int bestScore = -1;
            for (const QJsonValue &val : info) {
                const QJsonObject obj = val.toObject();
                QString candTitle = obj.value(QStringLiteral("songname")).toString();
                QString candArtist = obj.value(QStringLiteral("singername")).toString();
                splitCombinedTitle(candArtist, candTitle);
                int candDurationSec = obj.value(QStringLiteral("duration")).toInt();
                if (candDurationSec > 10000)
                    candDurationSec /= 1000; // tolerate ms-reported durations
                if (!isPlausibleMatch(q.artist, q.title, candArtist, candTitle,
                                      q.durationSec, candDurationSec, false))
                    continue;
                const int score = matchScore(q.artist, q.title, candArtist, candTitle,
                                             q.durationSec, candDurationSec, false);
                if (score > bestScore) {
                    bestScore = score;
                    hash = obj.value(QStringLiteral("hash")).toString();
                    if (durMs <= 0)
                        durMs = candDurationSec * 1000;
                }
            }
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
            // Best candidate by the same precise match (name fields
            // when the API provides them, otherwise duration); fall
            // back to the first candidate when nothing is scorable.
            QJsonObject cand = cands.first().toObject();
            {
                int bestScore = -1;
                QString bestArtist;
                QString bestTitle;
                int bestDurationSec = 0;
                for (const QJsonValue &val : cands) {
                    const QJsonObject obj = val.toObject();
                    QString candTitle = obj.value(QStringLiteral("songname")).toString();
                    if (candTitle.isEmpty())
                        candTitle = obj.value(QStringLiteral("title")).toString();
                    QString candArtist = obj.value(QStringLiteral("singername")).toString();
                    if (candArtist.isEmpty())
                        candArtist = obj.value(QStringLiteral("singer")).toString();
                    splitCombinedTitle(candArtist, candTitle);
                    int candDurationSec = obj.value(QStringLiteral("duration")).toInt();
                    if (candDurationSec > 10000)
                        candDurationSec /= 1000;
                    const int score = matchScore(q.artist, q.title, candArtist, candTitle,
                                                 q.durationSec, candDurationSec, false);
                    if (score > bestScore) {
                        bestScore = score;
                        cand = obj;
                        bestArtist = candArtist;
                        bestTitle = candTitle;
                        bestDurationSec = candDurationSec;
                    }
                }
                if (!bestTitle.isEmpty()
                    && !isPlausibleMatch(q.artist, q.title, bestArtist, bestTitle,
                                         q.durationSec, bestDurationSec, false)) {
                    // Named candidates exist but none plausibly match
                    // this song — try the next provider instead of
                    // downloading wrong lyrics.
                    runStep(q, nextStep);
                    return;
                }
            }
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

// YouLyPlus (ported from the Android youlyplus module): TTML first
// across five mirrors, then word-timed LRC. Each mirror is tried in
// order; the parallel race settles this provider only at the very end.
void LyricsClient::tryYouLyPlus(const Query &q, int nextStep) {
    static const QStringList kMirrors = {
        QStringLiteral("https://lyricsplus.binimum.org/"),
        QStringLiteral("https://lyricsplus.prjktla.my.id/"),
        QStringLiteral("https://lyricsplus.prjktla.workers.dev/"),
        QStringLiteral("https://lyricsplus.atomix.one/"),
        QStringLiteral("https://lyricsplus-seven.vercel.app/"),
    };
    auto makeRequest = std::make_shared<std::function<QNetworkRequest(const QString &)>>(
        [q](const QString &url) {
            QUrlQuery params;
            params.addQueryItem(QStringLiteral("title"), q.title);
            if (!q.artist.isEmpty())
                params.addQueryItem(QStringLiteral("artist"), q.artist);
            if (!q.album.isEmpty())
                params.addQueryItem(QStringLiteral("album"), q.album);
            if (q.durationSec > 0)
                params.addQueryItem(QStringLiteral("duration"), QString::number(q.durationSec));
            QUrl full(url);
            full.setQuery(params);
            QNetworkRequest req(full);
            req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
            req.setTransferTimeout(12000);
            return req;
        });

    // Heap-owned so the async mirror chain stays alive after this
    // stack frame returns (capturing stack std::functions by reference
    // would dangle on the first reply).
    auto tryLrcMirror = std::make_shared<std::function<void(int)>>();
    auto tryTtmlMirror = std::make_shared<std::function<void(int)>>();
    *tryTtmlMirror = [this, q, nextStep, makeRequest, tryLrcMirror, tryTtmlMirror](int index) {
        if (index >= kMirrors.size()) {
            (*tryLrcMirror)(0);
            return;
        }
        QNetworkReply *reply =
            trackReply(m_net->get((*makeRequest)(kMirrors.at(index) + QStringLiteral("v1/ttml/get"))));
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, q, nextStep, index, tryTtmlMirror]() {
                    reply->deleteLater();
                    if (q.gen != m_generation)
                        return;
                    if (reply->error() == QNetworkReply::NoError) {
                        const QString body = QString::fromUtf8(reply->readAll()).trimmed();
                        QString ttml;
                        if (body.startsWith(QLatin1Char('<'))) {
                            ttml = body;
                        } else {
                            ttml = QJsonDocument::fromJson(body.toUtf8())
                                         .object()
                                         .value(QStringLiteral("ttml"))
                                         .toString()
                                         .trimmed();
                        }
                        if (!ttml.isEmpty() && ttml.startsWith(QLatin1Char('<'))) {
                            acceptLyrics(q, q.rawArtist, q.rawTitle, ttml, Format::Ttml,
                                         QStringLiteral("YouLyPlus"), nextStep);
                            return;
                        }
                    }
                    (*tryTtmlMirror)(index + 1);
                });
    };
    *tryLrcMirror = [this, q, nextStep, makeRequest, tryLrcMirror](int index) {
        if (index >= kMirrors.size()) {
            runStep(q, nextStep);
            return;
        }
        QNetworkReply *reply =
            trackReply(m_net->get((*makeRequest)(kMirrors.at(index) + QStringLiteral("v2/lyrics/get"))));
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, q, nextStep, index, tryLrcMirror]() {
                    reply->deleteLater();
                    if (q.gen != m_generation)
                        return;
                    if (reply->error() == QNetworkReply::NoError) {
                        const QString lrc = parseYouLyPlusLyrics(reply->readAll());
                        if (!lrc.isEmpty()) {
                            acceptLyrics(q, q.rawArtist, q.rawTitle, lrc, detectFormat(lrc),
                                         QStringLiteral("YouLyPlus"), nextStep);
                            return;
                        }
                    }
                    (*tryLrcMirror)(index + 1);
                });
    };
    (*tryTtmlMirror)(0);
}

// YouTube auto-subtitles (Android parity: its InnerTube transcript
// provider). PC has no InnerTube client, so the pinned yt-dlp fetches
// the auto-caption WebVTT track and parseVttToLrc converts it.
void LyricsClient::tryYouTubeSubtitles(const Query &q, int nextStep) {
    if (q.videoId.isEmpty() || YtDlp::executable().isEmpty()) {
        runStep(q, nextStep);
        return;
    }
    if (m_ytSubProcess && m_ytSubProcess->state() == QProcess::Running)
        m_ytSubProcess->kill();
    const QString stem = QStringLiteral("moodify-ytsub-%1").arg(q.gen);
    const QString templatePath =
        QDir::tempPath() + QLatin1Char('/') + stem + QStringLiteral(".%(ext)s");
    auto *process = new QProcess(this);
    m_ytSubProcess = process;
    auto settled = std::make_shared<bool>(false);
    auto finish = [this, process, q, nextStep, stem, settled](const QString &lrc) {
        if (*settled)
            return;
        *settled = true;
        if (m_ytSubProcess == process)
            m_ytSubProcess = nullptr;
        process->deleteLater();
        // Best-effort cleanup of the subtitle file(s) we asked for.
        const QStringList files =
            QDir(QDir::tempPath()).entryList({stem + QStringLiteral(".*")}, QDir::Files);
        for (const QString &file : files)
            QFile::remove(QDir::tempPath() + QLatin1Char('/') + file);
        if (q.gen != m_generation)
            return;
        if (!lrc.isEmpty()) {
            acceptLyrics(q, q.rawArtist, q.rawTitle, lrc, Format::Lrc,
                         QStringLiteral("YouTube subtitles"), nextStep);
            return;
        }
        runStep(q, nextStep);
    };
    connect(process, &QProcess::errorOccurred, this,
            [finish](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart)
                    finish(QString());
            });
    connect(process, &QProcess::finished, this,
            [this, process, q, nextStep, stem, finish](int code, QProcess::ExitStatus status) {
                QString found;
                if (status == QProcess::NormalExit && code == 0) {
                    const QStringList files = QDir(QDir::tempPath())
                                                  .entryList({stem + QStringLiteral("*.vtt")}, QDir::Files);
                    for (const QString &file : files) {
                        QFile handle(QDir::tempPath() + QLatin1Char('/') + file);
                        if (handle.open(QIODevice::ReadOnly)) {
                            found = parseVttToLrc(handle.readAll());
                            break;
                        }
                    }
                }
                Q_UNUSED(q);
                Q_UNUSED(nextStep);
                finish(found);
            });
    const QStringList args = {
        QStringLiteral("--skip-download"), QStringLiteral("--write-auto-subs"),
        QStringLiteral("--sub-langs"), QStringLiteral("en.*"),
        QStringLiteral("--sub-format"), QStringLiteral("vtt"),
        QStringLiteral("--no-warnings"), QStringLiteral("--no-playlist"),
        QStringLiteral("-o"), templatePath,
        QStringLiteral("https://www.youtube.com/watch?v=%1").arg(q.videoId)};
    process->start(YtDlp::executable(), args);
    QTimer::singleShot(45000, process, [process, finish] {
        if (process->state() == QProcess::Running)
            process->kill();
        finish(QString());
    });
}


} // namespace moodify