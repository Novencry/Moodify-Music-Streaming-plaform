#include "LyricsClient.h"
#include "LyricsClient_p.h"

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <functional>

namespace moodify {

using namespace detail;

namespace {

const QString kMxmUA = QStringLiteral(
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");
const QString kMxmBase = QStringLiteral("https://apic-desktop.musixmatch.com/ws/1.1/");
const QString kMxmAppId = QStringLiteral("web-desktop-app-v1.0");
constexpr int kMxmTimeoutMs = 5000;
constexpr qint64 kMxmSecretTtl = 60LL * 60 * 1000;
constexpr qint64 kMxmTokenTtl = 24LL * 60 * 60 * 1000;
constexpr qint64 kMxmBlockedTtl = 30LL * 60 * 1000;
constexpr qint64 kMxmInitFailTtl = 5LL * 60 * 1000;

QByteArray g_mxmSecret;
qint64 g_mxmSecretAt = 0;
QByteArray g_mxmToken;
qint64 g_mxmTokenAt = 0;
qint64 g_mxmBlockedAt = 0;
qint64 g_mxmInitFailedAt = 0;

QUrl mxmSignedUrl(const QUrl &url, const QByteArray &secret) {
    const QByteArray message = url.toString(QUrl::FullyEncoded).toUtf8()
        + QDate::currentDate().toString(QStringLiteral("yyyyMMdd")).toUtf8();
    const QByteArray signature =
        QMessageAuthenticationCode::hash(message, secret, QCryptographicHash::Sha256).toBase64();
    QUrlQuery query(url);
    query.addQueryItem(QStringLiteral("signature"),
                       QString::fromLatin1(QUrl::toPercentEncoding(QString::fromLatin1(signature))));
    query.addQueryItem(QStringLiteral("signature_protocol"), QStringLiteral("sha256"));
    QUrl signedUrl = url;
    signedUrl.setQuery(query);
    return signedUrl;
}

bool mxmCircuitOpen() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (g_mxmBlockedAt && (now - g_mxmBlockedAt) < kMxmBlockedTtl) return true;
    if (g_mxmInitFailedAt && (now - g_mxmInitFailedAt) < kMxmInitFailTtl) return true;
    return false;
}

void mxmMarkInitFailed() {
    g_mxmInitFailedAt = QDateTime::currentMSecsSinceEpoch();
}

} // namespace

bool LyricsClient::isQueryDone(const Query &q) const {
    return q.gen != m_generation || (q.gen == m_parallelGen && m_parallelEmitted);
}

void LyricsClient::tryMusixmatch(const Query &q, int nextStep) {
    if (mxmCircuitOpen() || q.title.isEmpty() || q.artist.isEmpty()) {
        runStep(q, nextStep);
        return;
    }
    mxmEnsureSecret(q, nextStep, [this, q, nextStep] {
        mxmEnsureToken(q, nextStep, [this, q, nextStep] { mxmRunSearch(q, nextStep); });
    });
}

void LyricsClient::mxmEnsureSecret(const Query &q, int nextStep, std::function<void()> onReady) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!g_mxmSecret.isEmpty() && (now - g_mxmSecretAt) < kMxmSecretTtl) {
        onReady();
        return;
    }

    QNetworkRequest pageReq(QUrl(QStringLiteral("https://www.musixmatch.com/search")));
    pageReq.setHeader(QNetworkRequest::UserAgentHeader, kMxmUA);
    pageReq.setRawHeader("Cookie", "mxm_bab=AB");
    pageReq.setTransferTimeout(kMxmTimeoutMs);
    QNetworkReply *reply = trackReply(m_net->get(pageReq));
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep, onReady]() {
        reply->deleteLater();
        if (isQueryDone(q)) return;
        static const QRegularExpression bundleRe(
            QStringLiteral(R"re(src="([^"]*/_next/static/chunks/pages/_app-[^"]+\.js)")re"));
        QString bundleUrl;
        if (reply->error() == QNetworkReply::NoError) {
            auto it = bundleRe.globalMatch(QString::fromUtf8(reply->readAll()));
            while (it.hasNext())
                bundleUrl = it.next().captured(1);
        }
        if (bundleUrl.isEmpty()) {
            mxmMarkInitFailed();
            runStep(q, nextStep);
            return;
        }
        if (!bundleUrl.startsWith(QStringLiteral("http")))
            bundleUrl = QStringLiteral("https://www.musixmatch.com") + bundleUrl;

        QNetworkRequest bundleReq((QUrl(bundleUrl)));
        bundleReq.setHeader(QNetworkRequest::UserAgentHeader, kMxmUA);
        bundleReq.setTransferTimeout(kMxmTimeoutMs);
        QNetworkReply *bundleReply = trackReply(m_net->get(bundleReq));
        connect(bundleReply, &QNetworkReply::finished, this,
                [this, bundleReply, q, nextStep, onReady]() {
            bundleReply->deleteLater();
            if (isQueryDone(q)) return;
            static const QRegularExpression secretRe(
                QStringLiteral(R"re(from\(\s*"(.*?)"\s*\.split)re"));
            QByteArray secret;
            if (bundleReply->error() == QNetworkReply::NoError) {
                const QRegularExpressionMatch match =
                    secretRe.match(QString::fromUtf8(bundleReply->readAll()));
                if (match.hasMatch()) {
                    QString reversed = match.captured(1);
                    std::reverse(reversed.begin(), reversed.end());
                    secret = QByteArray::fromBase64(reversed.toLatin1());
                }
            }
            if (secret.isEmpty()) {
                mxmMarkInitFailed();
                runStep(q, nextStep);
                return;
            }
            g_mxmSecret = secret;
            g_mxmSecretAt = QDateTime::currentMSecsSinceEpoch();
            g_mxmInitFailedAt = 0;
            onReady();
        });
    });
}

void LyricsClient::mxmEnsureToken(const Query &q, int nextStep, std::function<void()> onReady) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!g_mxmToken.isEmpty() && (now - g_mxmTokenAt) < kMxmTokenTtl) {
        onReady();
        return;
    }
    g_mxmToken.clear();
    mxmApiGet(q, nextStep, QStringLiteral("token.get"), {},
              [this, q, nextStep, onReady](const QJsonObject &body) {
        const QString token = body.value(QStringLiteral("user_token")).toString();
        if (token.isEmpty()) {
            mxmMarkInitFailed();
            runStep(q, nextStep);
            return;
        }
        g_mxmToken = token.toUtf8();
        g_mxmTokenAt = QDateTime::currentMSecsSinceEpoch();
        onReady();
    });
}

void LyricsClient::mxmApiGet(const Query &q, int nextStep, const QString &method,
                             QUrlQuery params, std::function<void(const QJsonObject &)> onOk) {
    params.addQueryItem(QStringLiteral("app_id"), kMxmAppId);
    params.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    if (!g_mxmToken.isEmpty())
        params.addQueryItem(QStringLiteral("usertoken"), QString::fromUtf8(g_mxmToken));
    QUrl url(kMxmBase + method);
    url.setQuery(params);

    QNetworkRequest req(mxmSignedUrl(url, g_mxmSecret));
    req.setHeader(QNetworkRequest::UserAgentHeader, kMxmUA);
    req.setTransferTimeout(kMxmTimeoutMs);
    QNetworkReply *reply = trackReply(m_net->get(req));
    const bool isTokenRequest = method == QStringLiteral("token.get");
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, q, nextStep, onOk, isTokenRequest]() {
        reply->deleteLater();
        if (isQueryDone(q)) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (isTokenRequest)
                mxmMarkInitFailed();
            runStep(q, nextStep);
            return;
        }
        const QJsonObject message = QJsonDocument::fromJson(reply->readAll())
                                        .object().value(QStringLiteral("message")).toObject();
        const QJsonObject header = message.value(QStringLiteral("header")).toObject();
        const int status = header.value(QStringLiteral("status_code")).toInt();
        if (status == 401) {
            g_mxmToken.clear();
            if (header.value(QStringLiteral("hint")).toString() == QStringLiteral("captcha"))
                g_mxmBlockedAt = QDateTime::currentMSecsSinceEpoch();
        }
        if (status != 200) {
            if (isTokenRequest)
                mxmMarkInitFailed();
            runStep(q, nextStep);
            return;
        }
        onOk(message.value(QStringLiteral("body")).toObject());
    });
}

void LyricsClient::mxmRunSearch(const Query &q, int nextStep) {
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("q_track"), q.title);
    params.addQueryItem(QStringLiteral("q_artist"), q.artist);
    params.addQueryItem(QStringLiteral("f_has_lyrics"), QStringLiteral("true"));
    params.addQueryItem(QStringLiteral("page_size"), QStringLiteral("5"));
    mxmApiGet(q, nextStep, QStringLiteral("track.search"), params,
              [this, q, nextStep](const QJsonObject &body) {
        int bestScore = -1;
        int bestId = 0;
        for (const QJsonValue &v : body.value(QStringLiteral("track_list")).toArray()) {
            const QJsonObject t = v.toObject().value(QStringLiteral("track")).toObject();
            const int commonId = t.value(QStringLiteral("commontrack_id")).toInt();
            if (commonId <= 0 || t.value(QStringLiteral("has_subtitles")).toInt(1) == 0)
                continue;
            const QString candTitle = t.value(QStringLiteral("track_name")).toString();
            const QString candArtist = t.value(QStringLiteral("artist_name")).toString();
            const int candDuration = t.value(QStringLiteral("track_length")).toInt();
            if (!isPlausibleMatch(q.artist, q.title, candArtist, candTitle,
                                  q.durationSec, candDuration, true))
                continue;
            const int score = matchScore(q.artist, q.title, candArtist, candTitle,
                                         q.durationSec, candDuration, true);
            if (score > bestScore) {
                bestScore = score;
                bestId = commonId;
            }
        }
        if (bestId <= 0) {
            runStep(q, nextStep);
            return;
        }
        mxmRunSubtitle(q, nextStep, bestId);
    });
}

void LyricsClient::mxmRunSubtitle(const Query &q, int nextStep, int commontrackId) {
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("commontrack_id"), QString::number(commontrackId));
    params.addQueryItem(QStringLiteral("subtitle_format"), QStringLiteral("lrc"));
    mxmApiGet(q, nextStep, QStringLiteral("track.subtitle.get"), params,
              [this, q, nextStep](const QJsonObject &body) {
        const QString lrc = body.value(QStringLiteral("subtitle")).toObject()
                                .value(QStringLiteral("subtitle_body")).toString();
        if (detectFormat(lrc) != Format::Lrc) {
            runStep(q, nextStep);
            return;
        }
        acceptLyrics(q, q.rawArtist, q.rawTitle, lrc, Format::Lrc,
                     QStringLiteral("Musixmatch"), nextStep);
    });
}


} // namespace moodify
