#pragma once

// Shared lyrics-provider helpers: title/artist cleanup, LRC sniffing and
// candidate scoring. Internal to the LyricsClient TUs.

#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

#include <cmath>

namespace moodify::detail {


inline const QString kUserAgent = QStringLiteral("MusicPlayer/0.2 (https://github.com/MusicPlayer)");

inline QString cleanTitleForLyrics(QString title) {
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

inline QString cleanArtistForLyrics(QString artist) {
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

inline void splitCombinedTitle(QString &artist, QString &title) {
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

inline bool extractLrclibJson(const QJsonObject &obj, QString &outText, bool &outSynced) {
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

inline bool isTimestampedLrc(const QString &text) {
    static const QRegularExpression re(QStringLiteral(R"(\[\d{1,2}:\d{2}(?:\.\d+)?\])"));
    return re.match(text).hasMatch();
}

// --- Precise candidate matching -------------------------------------
// Providers that return a *list* of candidates (LRCLIB search, KuGou)
// used to pick by synced-ness/duration only, or simply the first hit —
// so a different song with the same title (or a cover) could win and
// the wrong lyrics were shown for the playing track. Score instead on
// normalized text identity first, duration second, synced last.

inline QString normalizeForMatch(QString text)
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

inline QSet<QString> matchTokens(const QString &normalized)
{
    QSet<QString> tokens;
    const QStringList parts = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &part : parts)
        tokens.insert(part);
    return tokens;
}

inline double tokenDice(const QSet<QString> &a, const QSet<QString> &b)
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

inline MatchParts scoreLyricsMatch(const QString &queryArtist, const QString &queryTitle,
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



} // namespace moodify::detail