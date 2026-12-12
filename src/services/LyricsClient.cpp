#include "LyricsClient.h"
#include "LyricsClient_p.h"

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
#include <QProcess>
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

#include <cmath>

namespace moodify {

using namespace detail;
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
        QStringLiteral("youlyplus"),
        QStringLiteral("youtube"),
        QStringLiteral("musixmatch"),
        QStringLiteral("lyricsovh"),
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
    if (m_ytSubProcess && m_ytSubProcess->state() == QProcess::Running)
        m_ytSubProcess->kill();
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
    const QString lyricsOvh = QStringLiteral("Lyrics.ovh");
    const bool fallbackEmpty = m_fallbackPlain.text.isEmpty() || m_fallbackPlain.gen != q.gen;
    const bool replacesLyricsOvh = provider != lyricsOvh && m_fallbackPlain.provider == lyricsOvh;
    if (fallbackEmpty || replacesLyricsOvh)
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
        } else if (p == QStringLiteral("youlyplus")) {
            tryYouLyPlus(q, i);
        } else if (p == QStringLiteral("youtube")) {
            tryYouTubeSubtitles(q, i);
        } else if (p == QStringLiteral("musixmatch")) {
            tryMusixmatch(q, i);
        } else if (p == QStringLiteral("lyricsovh")) {
            tryLyricsOvh(q, i);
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
        if (p == QStringLiteral("youlyplus")) {
            tryYouLyPlus(q, i + 1);
            return;
        }
        if (p == QStringLiteral("youtube")) {
            tryYouTubeSubtitles(q, i + 1);
            return;
        }
        if (p == QStringLiteral("musixmatch")) {
            tryMusixmatch(q, i + 1);
            return;
        }
        if (p == QStringLiteral("lyricsovh")) {
            tryLyricsOvh(q, i + 1);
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

namespace {

// "[mm:ss.mmm]" / "<mm:ss.mmm>" — millisecond precision when bracketed
// (word tags), centiseconds are enough for plain LRC lines.
QString lrcStamp(qint64 timeMs, bool bracketed, bool millis)
{
    const qint64 safe = qMax<qint64>(0, timeMs);
    const qint64 minutes = safe / 60000;
    const qint64 seconds = (safe % 60000) / 1000;
    const qint64 frac = millis ? safe % 1000 : (safe % 1000) / 10;
    const QString body = QStringLiteral("%1:%2.%3")
                             .arg(minutes, 2, 10, QLatin1Char('0'))
                             .arg(seconds, 2, 10, QLatin1Char('0'))
                             .arg(frac, millis ? 3 : 2, 10, QLatin1Char('0'));
    return bracketed ? QLatin1Char('[') + body + QLatin1Char(']') : QLatin1Char('<') + body + QLatin1Char('>');
}

bool parseVttTimestamp(const QString &text, qint64 &outMs)
{
    // "hh:mm:ss.mmm" or "mm:ss.mmm" (YouTube auto-captions use the former).
    static const QRegularExpression re(QStringLiteral(R"(^(?:(\d+):)?(\d{1,2}):(\d{2})\.(\d{1,3})$)" ));
    const auto match = re.match(text.trimmed());
    if (!match.hasMatch())
        return false;
    const qint64 hours = match.captured(1).toLongLong();
    const qint64 minutes = match.captured(2).toLongLong();
    const qint64 seconds = match.captured(3).toLongLong();
    QString frac = match.captured(4);
    while (frac.size() < 3)
        frac.append(QLatin1Char('0'));
    outMs = ((hours * 60 + minutes) * 60 + seconds) * 1000 + frac.left(3).toLongLong();
    return true;
}

} // namespace

QString LyricsClient::parseYouLyPlusLyrics(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    const QJsonArray lines = root.value(QStringLiteral("lyrics")).toArray();
    if (lines.isEmpty())
        return QString();

    const bool wordTimed = root.value(QStringLiteral("type")).toString()
                               .compare(QStringLiteral("Word"), Qt::CaseInsensitive) == 0;
    QStringList out;
    bool anyTimed = false;
    for (const QJsonValue &entry : lines) {
        const QJsonObject line = entry.toObject();
        if (!line.contains(QStringLiteral("time")))
            continue;
        anyTimed = true;
        const qint64 timeMs = line.value(QStringLiteral("time")).toVariant().toLongLong();
        QString text = lrcStamp(timeMs, true, true);
        const QJsonArray syllabus = line.value(QStringLiteral("syllabus")).toArray();
        bool usedSyllabus = false;
        if (wordTimed && !syllabus.isEmpty()) {
            for (const QJsonValue &s : syllabus) {
                const QJsonObject syllable = s.toObject();
                const QString stext = syllable.value(QStringLiteral("text")).toString();
                if (stext.isEmpty() || !syllable.contains(QStringLiteral("time")))
                    continue;
                text += lrcStamp(syllable.value(QStringLiteral("time")).toVariant().toLongLong(),
                                 false, true)
                    + stext;
                usedSyllabus = true;
            }
        }
        if (!usedSyllabus)
            text += line.value(QStringLiteral("text")).toString();
        out.append(text);
    }
    if (anyTimed) {
        const QString joined = out.join(QLatin1Char('\n'));
        return joined.trimmed().isEmpty() ? QString() : joined;
    }

    QStringList plain;
    for (const QJsonValue &entry : lines) {
        const QString text = entry.toObject().value(QStringLiteral("text")).toString().trimmed();
        if (!text.isEmpty())
            plain.append(text);
    }
    return plain.join(QLatin1Char('\n'));
}

QString LyricsClient::parseVttToLrc(const QByteArray &vtt)
{
    static const QRegularExpression tagRe(QStringLiteral(R"(<[^>]*>)"));
    const QStringList rawLines = QString::fromUtf8(vtt).split(QLatin1Char('\n'));
    QStringList out;
    QString previous;
    for (int i = 0; i < rawLines.size(); ++i) {
        const QString line = rawLines.at(i).trimmed();
        const int arrow = line.indexOf(QStringLiteral(" --> "));
        if (arrow < 0)
            continue;
        qint64 startMs = 0;
        if (!parseVttTimestamp(line.left(arrow), startMs))
            continue;
        QStringList cue;
        for (++i; i < rawLines.size(); ++i) {
            const QString cueLine = rawLines.at(i).trimmed();
            if (cueLine.isEmpty())
                break;
            const QString stripped = QString(cueLine).remove(tagRe).simplified();
            if (!stripped.isEmpty())
                cue.append(stripped);
        }
        --i;
        QString text = cue.join(QStringLiteral(" "));
        if (text.isEmpty())
            continue;
        // Auto-captions roll: each cue repeats the previous text and
        // appends the new words. Emit only the new portion (with this
        // cue's timestamp); identical repeats emit nothing.
        if (!previous.isEmpty() && text.startsWith(previous)) {
            text = text.mid(previous.size()).trimmed();
            if (text.isEmpty())
                continue;
        }
        out.append(lrcStamp(startMs, true, false) + text);
        previous = cue.join(QStringLiteral(" "));
    }
    return out.join(QLatin1Char('\n'));
}


} // namespace moodify
