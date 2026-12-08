#include "SpotifyTrackResolver.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace moodify {

namespace {

constexpr int kPageTimeoutMs = 15000;

QString matchFilePath()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + QStringLiteral("/MusicPlayer");
    return base + QStringLiteral("/spotify-matches.json");
}

QJsonObject loadMatches()
{
    QFile file(matchFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

void saveMatches(const QJsonObject &matches)
{
    QDir().mkpath(QFileInfo(matchFilePath()).absolutePath());
    QSaveFile file(matchFilePath());
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(matches).toJson(QJsonDocument::Compact));
    file.commit();
}

QString decodeEntities(QString text)
{
    static const QRegularExpression numeric(QStringLiteral(R"(&#(x[0-9a-fA-F]+|\d+);)"));
    QString out;
    int last = 0;
    auto it = numeric.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString code = m.captured(1);
        const uint value = code.startsWith(QLatin1Char('x')) ? code.mid(1).toUInt(nullptr, 16)
                                                             : code.toUInt();
        out += text.mid(last, m.capturedStart() - last);
        const char32_t ch = value;
        if (ch)
            out += QString::fromUcs4(&ch, 1);
        last = m.capturedEnd();
    }
    out += text.mid(last);
    out.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    out.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    out.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    out.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return out.trimmed();
}

QString pick(const QString &html, const QString &pattern)
{
    const QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(html);
    return m.hasMatch() ? decodeEntities(m.captured(1)) : QString();
}

} // namespace

SpotifyTrackResolver::SpotifyTrackResolver(QObject *parent)
    : QObject(parent), m_network(new QNetworkAccessManager(this))
{
}

bool SpotifyTrackResolver::isTrackId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9]{22}$"));
    return pattern.match(id).hasMatch();
}

SpotifyTrackMeta SpotifyTrackResolver::parsePage(const QByteArray &htmlBytes)
{
    const QString html = QString::fromUtf8(htmlBytes);

    const QString track = pick(html, QStringLiteral(R"re(<meta property="og:title" content="([^"]+)")re"));
    const QString description =
        pick(html, QStringLiteral(R"re(<meta property="og:description" content="([^"]+)")re"));
    const QString pageTitle = pick(html, QStringLiteral(R"(<title[^>]*>([^<]+)</title>)"));
    const QString duration = pick(html, QStringLiteral(R"re(<meta name="music:duration" content="(\d+)")re"));

    QString artist;
    if (!description.isEmpty()) {
        static const QRegularExpression year(QStringLiteral(R"(^\d{4}$)"));
        const QStringList parts = description.split(QChar(0x00B7), Qt::SkipEmptyParts);
        for (const QString &raw : parts) {
            const QString part = raw.trimmed();
            if (part.isEmpty() || part == track || year.match(part).hasMatch()
                || part.compare(QStringLiteral("song"), Qt::CaseInsensitive) == 0)
                continue;
            artist = part;
            break;
        }
    }
    if (artist.isEmpty() && !pageTitle.isEmpty()) {
        static const QRegularExpression byArtist(QStringLiteral(R"(by\s+([^|]+?)\s*\|)"),
                                                 QRegularExpression::CaseInsensitiveOption);
        const auto m = byArtist.match(pageTitle);
        if (m.hasMatch())
            artist = m.captured(1).trimmed();
    }

    SpotifyTrackMeta meta;
    meta.title = track;
    meta.artist = artist;
    meta.durationSec = duration.toInt();
    return meta;
}

QString SpotifyTrackResolver::searchQuery(const SpotifyTrackMeta &meta)
{
    return meta.artist.isEmpty() ? meta.title + QStringLiteral(" audio")
                                 : meta.artist + QStringLiteral(" - ") + meta.title + QStringLiteral(" audio");
}

SpotifyTrackResolver::Match SpotifyTrackResolver::cachedMatch(const QString &spotifyId)
{
    const QJsonObject entry = loadMatches().value(spotifyId).toObject();
    return {entry.value(QStringLiteral("v")).toString(), entry.value(QStringLiteral("t")).toString()};
}

void SpotifyTrackResolver::rememberMatch(const QString &spotifyId, const Match &match)
{
    if (spotifyId.isEmpty() || match.videoId.isEmpty())
        return;
    QJsonObject matches = loadMatches();
    matches.insert(spotifyId, QJsonObject{{QStringLiteral("v"), match.videoId},
                                          {QStringLiteral("t"), match.videoTitle}});
    saveMatches(matches);
}

void SpotifyTrackResolver::forgetMatch(const QString &spotifyId)
{
    QJsonObject matches = loadMatches();
    if (!matches.contains(spotifyId))
        return;
    matches.remove(spotifyId);
    saveMatches(matches);
}

void SpotifyTrackResolver::fetchMeta(const QString &spotifyId, QObject *context,
                                     std::function<void(const SpotifyTrackMeta &)> done)
{
    if (!isTrackId(spotifyId)) {
        done({});
        return;
    }

    QNetworkRequest request(QUrl(QStringLiteral("https://open.spotify.com/track/") + spotifyId));
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36"));
    request.setRawHeader("Accept-Language", "en-US,en;q=0.9");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kPageTimeoutMs);

    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, context ? context : this,
            [reply, done = std::move(done)]() {
                const bool ok = reply->error() == QNetworkReply::NoError;
                const QByteArray body = ok ? reply->readAll() : QByteArray();
                reply->deleteLater();
                done(ok ? parsePage(body) : SpotifyTrackMeta());
            });
}

} // namespace moodify
