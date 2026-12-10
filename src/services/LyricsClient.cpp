#include "LyricsClient.h"

#ifdef MOODIFY_ARCH_MODULES
#include "ArchModuleManager.h"
#endif

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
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

// --- Precise candidate matching -------------------------------------
// Providers that return a *list* of candidates (LRCLIB search, KuGou)
// used to pick by synced-ness/duration only, or simply the first hit —
// so a different song with the same title (or a cover) could win and
// the wrong lyrics were shown for the playing track. Score instead on
// normalized text identity first, duration second, synced last.

QString normalizeForMatch(QString text)
{
    text = text.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        if (ch.category() == QChar::Mark_NonSpacing)
            continue; // combining diacritic: "Beyoncé" -> "beyonce"
        out.append(ch.isLetterOrNumber() ? ch.toLower() : QLatin1Char(' '));
    }
    return out.simplified();
}

QSet<QString> matchTokens(const QString &normalized)
{
    QSet<QString> tokens;
    const QStringList parts = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &part : parts)
        tokens.insert(part);
    return tokens;
}

double tokenDice(const QSet<QString> &a, const QSet<QString> &b)
{
    if (a.isEmpty() || b.isEmpty())
        return 0.0;
    int common = 0;
    for (const QString &token : a) {
        if (b.contains(token))
            ++common;
    }
    return 2.0 * common / double(a.size() + b.size());
}

struct MatchParts {
    int total = 0;
    bool titleStrong = false;
    bool artistContradicted = false;
};

MatchParts scoreLyricsMatch(const QString &queryArtist, const QString &queryTitle,
                            const QString &candArtist, const QString &candTitle,
                            int queryDurationSec, int candDurationSec, bool synced)
{
    const QString qTitle = normalizeForMatch(cleanTitleForLyrics(queryTitle));
    const QString cTitle = normalizeForMatch(cleanTitleForLyrics(candTitle));
    const QString qArtist = normalizeForMatch(cleanArtistForLyrics(queryArtist));
    const QString cArtist = normalizeForMatch(cleanArtistForLyrics(candArtist));

    int titleScore = 0;
    bool strong = false;
    if (!qTitle.isEmpty() && qTitle == cTitle) {
        titleScore = 60;
        strong = true;
    } else if (!qTitle.isEmpty() && !cTitle.isEmpty()
               && (cTitle.contains(qTitle) || qTitle.contains(cTitle))) {
        titleScore = 45;
        strong = true;
    } else {
        const double dice = tokenDice(matchTokens(qTitle), matchTokens(cTitle));
        titleScore = int(dice * 45.0);
        strong = dice >= 0.6;
    }

    int artistScore = 0;
    bool artistContradicted = false;
    if (!qArtist.isEmpty() && !cArtist.isEmpty()) {
        if (qArtist == cArtist) {
            artistScore = 40;
        } else if (cArtist.contains(qArtist) || qArtist.contains(cArtist)) {
            artistScore = 28;
        } else {
            const double dice = tokenDice(matchTokens(qArtist), matchTokens(cArtist));
            // A positively different artist (same-title cover/other
            // song) is penalized, not merely unrewarded — and vetoed
            // outright in isPlausibleMatch, since exact title +
            // duration + synced bonus could otherwise outscore it.
            artistContradicted = dice == 0.0;
            artistScore = dice > 0.0 ? int(dice * 25.0) : -30;
        }
    }

    int durationScore = 0;
    if (queryDurationSec > 0 && candDurationSec > 0) {
        const int diff = std::abs(candDurationSec - queryDurationSec);
        if (diff <= 2)
            durationScore = 20;
        else if (diff <= 5)
            durationScore = 14;
        else if (diff <= 10)
            durationScore = 8;
        else if (diff > 20)
            durationScore = -qMin(15, 5 + (diff - 20) / 10);
    }

    MatchParts parts;
    parts.titleStrong = strong;
    parts.artistContradicted = artistContradicted;
    parts.total = titleScore + artistScore + durationScore + (synced ? 10 : 0);
    return parts;
}

} // namespace

int LyricsClient::matchScore(const QString &queryArtist, const QString &queryTitle,
                             const QString &candArtist, const QString &candTitle,
                             int queryDurationSec, int candDurationSec, bool synced)
{
    return scoreLyricsMatch(queryArtist, queryTitle, candArtist, candTitle,
                            queryDurationSec, candDurationSec, synced)
        .total;
}

bool LyricsClient::isPlausibleMatch(const QString &queryArtist, const QString &queryTitle,
                                    const QString &candArtist, const QString &candTitle,
                                    int queryDurationSec, int candDurationSec, bool synced)
{
    const MatchParts parts = scoreLyricsMatch(queryArtist, queryTitle, candArtist, candTitle,
                                              queryDurationSec, candDurationSec, synced);
    return parts.titleStrong && !parts.artistContradicted && parts.total >= 55;
}

LyricsClient::LyricsClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_net(network) {
    qRegisterMetaType<LyricsClient::Format>("LyricsClient::Format");
    m_cacheSaveTimer = new QTimer(this);
    m_cacheSaveTimer->setSingleShot(true);
    m_cacheSaveTimer->setInterval(1500);
    connect(m_cacheSaveTimer, &QTimer::timeout, this, &LyricsClient::saveDiskCache);
    loadDiskCache();
}

namespace {
QString lyricsCachePath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/lyrics-cache.json");
}
} // namespace

void LyricsClient::cacheLyrics(const QString &key, const CacheEntry &entry)
{
    while (m_cache.size() > 256)
        m_cache.remove(m_cache.begin().key());
    m_cache.insert(key, entry);
    if (m_cacheSaveTimer)
        m_cacheSaveTimer->start();
}

void LyricsClient::loadDiskCache()
{
    QFile file(lyricsCachePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    const QJsonObject root = doc.object();
    for (auto it = root.begin(); it != root.end(); ++it) {
        const QJsonObject entry = it.value().toObject();
        CacheEntry cached;
        cached.text = entry.value(QStringLiteral("text")).toString();
        cached.provider = entry.value(QStringLiteral("provider")).toString();
        const int format = entry.value(QStringLiteral("format")).toInt();
        cached.format = format >= 0 && format <= int(Format::Ttml)
                            ? static_cast<Format>(format)
                            : Format::Plain;
        if (!cached.text.isEmpty())
            m_cache.insert(it.key(), cached);
    }
}

void LyricsClient::saveDiskCache()
{
    // Serialize + write off the GUI thread: the cache holds up to 256
    // lyric texts (megabytes of JSON), and writing that synchronously
    // 1.5 s after every fetch visibly hitched playback/lyrics.
    const QHash<QString, CacheEntry> snapshot = m_cache;
    const QString path = lyricsCachePath();
    QThreadPool::globalInstance()->start([snapshot, path] {
        QJsonObject root;
        for (auto it = snapshot.constBegin(); it != snapshot.constEnd(); ++it) {
            QJsonObject entry;
            entry.insert(QStringLiteral("text"), it.value().text);
            entry.insert(QStringLiteral("format"), int(it.value().format));
            entry.insert(QStringLiteral("provider"), it.value().provider);
            root.insert(it.key(), entry);
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return;
        file.write(QJsonDocument(root).toJson());
        file.commit();
    });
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
        QStringLiteral("musixmatch"),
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
    // Parallel race: providers run concurrently, so replies are
    // tracked in a set instead of aborting the previous one.
    m_replies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        m_replies.remove(reply);
    });
    return reply;
}

void LyricsClient::abortAllReplies()
{
    const QSet<QNetworkReply *> replies = m_replies;
    m_replies.clear();
    for (QNetworkReply *reply : replies)
        reply->abort();
}

void LyricsClient::cancel() {
    ++m_generation;
    abortAllReplies();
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

    abortAllReplies();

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

    startParallel(q);
}

void LyricsClient::acceptLyrics(const Query &q, const QString &artist, const QString &title,
                                const QString &text, Format format, const QString &provider,
                                int nextStep) {
    if (q.gen != m_generation)
        return;
    // Parallel race already produced a result for this generation
    // (a synced hit aborting its siblings lands here too): ignore.
    if (q.gen == m_parallelGen && m_parallelEmitted)
        return;
    if (format == Format::Lrc || format == Format::Ttml) {
        if (m_parallel && q.gen == m_parallelGen) {
            // First synced hit wins the race: stop the rest.
            m_parallelEmitted = true;
            abortAllReplies();
        }
        m_fallbackPlain = {};
        cacheLyrics(cacheKeyFor(q.artist, q.title), {text, format, provider});
        emit lyricsReady(artist, title, text, format, provider);
        return;
    }
    if (m_fallbackPlain.text.isEmpty() || m_fallbackPlain.gen != q.gen)
        m_fallbackPlain = {artist, title, text, format, provider, q.gen};
    runStep(q, nextStep);
}

void LyricsClient::startParallel(const Query &q)
{
    const QStringList providers = allProviders();
    m_parallel = false;
    m_parallelEmitted = false;
    m_parallelGen = 0;
    m_pendingProviders = 0;
    m_settledProviders.clear();
    m_fallbackPlain = {};

    QVector<int> enabled;
    for (int i = 0; i < providers.size(); ++i) {
        if (isProviderEnabled(providers.at(i)))
            enabled.append(i);
    }
    if (enabled.isEmpty()) {
        // Nothing to race: the sequential tail emits lyricsFailed.
        runStep(q, 0);
        return;
    }

    m_parallel = true;
    m_parallelGen = q.gen;
    m_pendingProviders = enabled.size();
    for (int i : enabled) {
        const QString &p = providers.at(i);
        // nextStep carries the provider's allProviders() index, which
        // settleProvider uses to dedupe per-provider completion.
        if (p == QStringLiteral("lrclib")) {
            tryLrclib(q, i);
        } else if (p == QStringLiteral("simpmusic")) {
            trySimpMusic(q, i);
        } else if (p == QStringLiteral("betterlyrics")) {
            tryBetterLyrics(q, i);
        } else if (p == QStringLiteral("unison")) {
            tryUnison(q, i);
        } else if (p == QStringLiteral("paxsenix")) {
            tryPaxsenix(q, i);
        } else if (p == QStringLiteral("binimum")) {
            tryBinimum(q, i);
        } else if (p == QStringLiteral("lrcred")) {
            tryLrcRed(q, i);
        } else if (p == QStringLiteral("kugou")) {
            tryKuGou(q, i);
        } else if (p == QStringLiteral("megalobiz")) {
            tryMegalobiz(q, i);
        } else if (p == QStringLiteral("musixmatch")) {
            tryMusixmatch(q, i);
        }
    }
}

void LyricsClient::settleProvider(const Query &q, int providerIndex)
{
    if (!m_parallel || q.gen != m_parallelGen || q.gen != m_generation)
        return;
    if (m_parallelEmitted)
        return;
    // Each provider settles exactly once, however its internal stages
    // (LRCLIB get->search, KuGou's three hops, Paxsenix search->fetch)
    // ended: synced hits emit from acceptLyrics and never reach here,
    // plain hits and failures settle through runStep.
    if (m_settledProviders.contains(providerIndex))
        return;
    m_settledProviders.insert(providerIndex);
    if (--m_pendingProviders > 0)
        return;

    // Everyone settled without a synced hit: the first plain hit is
    // the fallback (same rule the sequential waterfall applied at the
    // end of its chain), otherwise the fetch failed.
    m_parallelEmitted = true;
    if (!m_fallbackPlain.text.isEmpty() && m_fallbackPlain.gen == q.gen) {
        const FallbackPlain fallback = m_fallbackPlain;
        m_fallbackPlain = {};
        cacheLyrics(cacheKeyFor(q.artist, q.title),
                    {fallback.text, fallback.format, fallback.provider});
        emit lyricsReady(fallback.artist, fallback.title, fallback.text,
                         fallback.format, fallback.provider);
        return;
    }
    emit lyricsFailed(q.rawArtist, q.rawTitle, tr("No lyrics found across enabled providers."));
}

void LyricsClient::runStep(const Query &q, int stepIndex) {
    if (q.gen != m_generation)
        return;

    // Parallel race: a provider reaching its end means "settle", not
    // "advance to the next provider" (they are all already running).
    if (q.gen == m_parallelGen && m_parallel) {
        settleProvider(q, stepIndex);
        return;
    }
    if (q.gen == m_parallelGen && m_parallelEmitted)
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
        if (p == QStringLiteral("musixmatch")) {
            tryMusixmatch(q, i + 1);
            return;
        }
    }

    if (!m_fallbackPlain.text.isEmpty() && m_fallbackPlain.gen == q.gen) {
        const FallbackPlain fallback = m_fallbackPlain;
        m_fallbackPlain = {};
        cacheLyrics(cacheKeyFor(q.artist, q.title),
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
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, nextStep, onOk]() {
        reply->deleteLater();
        if (isQueryDone(q)) return;
        if (reply->error() != QNetworkReply::NoError) {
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

