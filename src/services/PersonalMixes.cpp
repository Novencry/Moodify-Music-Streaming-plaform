#include "PersonalMixes.h"

#include <QPair>

#include <algorithm>
#include <cmath>

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>

namespace moodify {
namespace {

bool eligibleAll(const Track &track, const RadioPreferences &prefs)
{
    if (track.title.trimmed().isEmpty())
        return false;
    if (!tasteEligible(track, prefs))
        return false;
    if (prefs.offlineOnly && track.localFile.isEmpty())
        return false;
    if (track.durationSec > 0 && (track.durationSec < 45 || track.durationSec > 900))
        return false;
    return true;
}

QString norm(const QString &text)
{
    return text.simplified().toLower();
}

// Deduped candidate pool in a stable order: history, all-time top
// tracks, library, then catalog.
QVector<Track> candidatePool(const PersonalizationInputs &inputs)
{
    QVector<Track> pool;
    QSet<QString> seen;
    const auto addAll = [&pool, &seen](const QVector<Track> &tracks) {
        for (const Track &track : tracks) {
            const QString key = trackKey(track);
            if (!seen.contains(key)) {
                seen.insert(key);
                pool.append(track);
            }
        }
    };
    addAll(inputs.history);
    QVector<Track> top;
    for (const TopTrack &entry : inputs.topTracksAllTime)
        top.append(entry.track);
    addAll(top);
    addAll(inputs.libraryTracks);
    addAll(inputs.catalogTracks);
    return pool;
}

// Greedy artist-diverse pick over scored candidates (same penalties as
// the radio/autoplay shaping).
void pickGreedy(QVector<QPair<Track, int>> &pool, QVector<Track> &result, int limit)
{
    QHash<QString, int> artistCounts;
    QString previous;
    while (!pool.isEmpty() && static_cast<int>(result.size()) < limit) {
        int bestIndex = -1;
        int bestScore = -1000000;
        for (int i = 0; i < pool.size(); ++i) {
            int adjusted = pool.at(i).second;
            const QString artist = norm(pool.at(i).first.artist);
            if (!artist.isEmpty() && artist == previous)
                adjusted -= 30;
            if (artistCounts.value(artist) >= 2)
                adjusted -= 20;
            if (adjusted > bestScore) {
                bestScore = adjusted;
                bestIndex = i;
            }
        }
        if (bestIndex < 0)
            break;
        const Track chosen = pool.takeAt(bestIndex).first;
        previous = norm(chosen.artist);
        artistCounts[previous] += 1;
        result.append(chosen);
    }
}

QSet<QString> topArtistKeys(const QVector<TopArtist> &artists)
{
    QSet<QString> keys;
    for (const TopArtist &artist : artists)
        keys.insert(norm(artist.name));
    return keys;
}

// --- Local recommendation signals (no paid services) -------------------
// Three free, on-device signals complement the rule-based scoring:
//   * audio-feature profile: loudness/brightness/tempo the listener's
//     favorites share, matched against locally analyzed tracks — this
//     is the cold-start path for songs with zero plays;
//   * history co-occurrence: tracks repeatedly played next to anchors
//     (recent favorites / liked songs) — a tiny local collaborative
//     filter over the user's own sequence history;
//   * text tokens: artist/genre/album/title words from favorites,
//     matched against candidates (a poor-man's text embedding).
struct TasteProfile {
    bool valid = false;
    double energy = 0;
    double logCentroid = 0;
    double logTempo = 0;
    bool hasTempo = false;
    double zeroCrossingRate = 0;
    QHash<QString, int> coOccurrence; // track key -> plays next to an anchor
    QHash<QString, int> textTokens; // token -> favorite-track count
    int textTokenTracks = 0;
};

QSet<QString> textTokensOf(const Track &track)
{
    static const QSet<QString> kStopWords = {
        QStringLiteral("the"), QStringLiteral("and"), QStringLiteral("feat"),
        QStringLiteral("ft"), QStringLiteral("with"), QStringLiteral("for")};
    QSet<QString> tokens;
    const QString text = norm(track.artist + QLatin1Char(' ') + track.genre + QLatin1Char(' ')
                              + track.album + QLatin1Char(' ') + track.title);
    QString current;
    const auto flush = [&tokens, &current] {
        if (current.size() >= 3 && !kStopWords.contains(current))
            tokens.insert(current);
        current.clear();
    };
    for (const QChar ch : text) {
        if (ch.isLetterOrNumber())
            current += ch;
        else
            flush();
    }
    flush();
    return tokens;
}

TasteProfile buildTasteProfile(const PersonalizationInputs &inputs)
{
    TasteProfile profile;
    QSet<QString> anchors;
    for (const TopTrack &entry : inputs.topTracks30d)
        anchors.insert(trackKey(entry.track));
    for (const QString &key : inputs.prefs.likedTrackKeys)
        anchors.insert(key);

    double energySum = 0;
    double centroidSum = 0;
    double tempoSum = 0;
    double tempoWeight = 0;
    double zcrSum = 0;
    double featureWeight = 0;
    const auto addFeatures = [&](const QString &key, double weight) {
        const auto it = inputs.audioFeatures.constFind(key);
        if (it == inputs.audioFeatures.constEnd() || !it->isValid() || weight <= 0)
            return;
        energySum += it->energy * weight;
        centroidSum += std::log2(qMax(1.0, it->centroidHz)) * weight;
        zcrSum += it->zeroCrossingRate * weight;
        if (it->tempoBpm > 0) {
            tempoSum += std::log2(it->tempoBpm) * weight;
            tempoWeight += weight;
        }
        featureWeight += weight;
    };
    for (const TopTrack &entry : inputs.topTracksAllTime)
        addFeatures(trackKey(entry.track), qMin(50, entry.plays));
    for (const Track &track : inputs.libraryTracks) {
        if (inputs.prefs.likedTrackKeys.contains(trackKey(track)))
            addFeatures(trackKey(track), 6.0);
    }
    if (featureWeight > 0) {
        profile.valid = true;
        profile.energy = energySum / featureWeight;
        profile.logCentroid = centroidSum / featureWeight;
        profile.zeroCrossingRate = zcrSum / featureWeight;
        if (tempoWeight > 0) {
            profile.hasTempo = true;
            profile.logTempo = tempoSum / tempoWeight;
        }
    }

    // Adjacent plays in history (newest first): a neighbor of an anchor
    // earns co-occurrence credit.
    for (int i = 0; i + 1 < inputs.history.size(); ++i) {
        const QString a = trackKey(inputs.history.at(i));
        const QString b = trackKey(inputs.history.at(i + 1));
        if (a == b)
            continue;
        if (anchors.contains(a) && !anchors.contains(b))
            profile.coOccurrence[b] += 1;
        else if (anchors.contains(b) && !anchors.contains(a))
            profile.coOccurrence[a] += 1;
    }

    const auto addTokens = [&profile](const Track &track) {
        for (const QString &token : textTokensOf(track))
            profile.textTokens[token] += 1;
        profile.textTokenTracks += 1;
    };
    for (const TopTrack &entry : inputs.topTracks30d)
        addTokens(entry.track);
    for (const Track &track : inputs.libraryTracks) {
        if (inputs.prefs.likedTrackKeys.contains(trackKey(track)))
            addTokens(track);
    }
    return profile;
}

int profileBonus(const Track &candidate, const PersonalizationInputs &inputs,
                 const TasteProfile &profile)
{
    int bonus = 0;
    const QString key = trackKey(candidate);

    const auto featureIt = inputs.audioFeatures.constFind(key);
    if (profile.valid && featureIt != inputs.audioFeatures.constEnd() && featureIt->isValid()) {
        const AudioFeatures &features = featureIt.value();
        const double dEnergy = std::abs(features.energy - profile.energy) * 2.0;
        const double dCentroid =
            std::abs(std::log2(qMax(1.0, features.centroidHz)) - profile.logCentroid) * 0.8;
        double dTempo = 0.0;
        if (profile.hasTempo && features.tempoBpm > 0) {
            const double diff = std::abs(std::log2(features.tempoBpm) - profile.logTempo);
            // Octave equivalence: 70 and 140 BPM are the same groove.
            dTempo = std::abs(diff - std::round(diff)) * 1.6;
        }
        const double dZcr = std::abs(features.zeroCrossingRate - profile.zeroCrossingRate) * 4.0;
        const double distance =
            std::sqrt(dEnergy * dEnergy + dCentroid * dCentroid + dTempo * dTempo + dZcr * dZcr);
        const double similarity = 1.0 / (1.0 + 2.0 * distance);
        bonus += static_cast<int>(std::round(similarity * 35.0));
    }

    bonus += qMin(25, profile.coOccurrence.value(key, 0) * 9);

    if (profile.textTokenTracks > 0) {
        int overlap = 0;
        for (const QString &token : textTokensOf(candidate)) {
            if (profile.textTokens.value(token, 0) > 0)
                overlap += 1;
        }
        bonus += qMin(24, overlap * 6);
    }
    return qMin(bonus, 70);
}

} // namespace

QVector<Track> applyAiRerank(const QVector<Track> &tracks, const QVector<int> &indices)
{
    QVector<Track> result;
    result.reserve(tracks.size());
    QSet<int> used;
    for (const int index : indices) {
        if (index < 0 || index >= tracks.size() || used.contains(index))
            continue;
        used.insert(index);
        result.append(tracks.at(index));
    }
    for (int i = 0; i < tracks.size(); ++i) {
        if (!used.contains(i))
            result.append(tracks.at(i));
    }
    return result;
}

QString smartRuleToParams(const SmartRule &rule)
{
    QJsonObject object;
    object.insert(QStringLiteral("minListenedSec"), rule.minListenedSec);
    object.insert(QStringLiteral("minAgeDays"), rule.minAgeDays);
    object.insert(QStringLiteral("maxAgeDays"), rule.maxAgeDays);
    object.insert(QStringLiteral("likedOnly"), rule.likedOnly);
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

SmartRule smartRuleFromParams(const QString &params)
{
    SmartRule rule;
    const QJsonObject object = QJsonDocument::fromJson(params.toUtf8()).object();
    rule.minListenedSec = object.value(QStringLiteral("minListenedSec")).toInt();
    rule.minAgeDays = object.value(QStringLiteral("minAgeDays")).toInt();
    rule.maxAgeDays = object.value(QStringLiteral("maxAgeDays")).toInt();
    rule.likedOnly = object.value(QStringLiteral("likedOnly")).toBool();
    return rule;
}

GeneratedPlaylist buildDiscoverWeekly(const PersonalizationInputs &inputs, int limit)
{
    GeneratedPlaylist result;
    result.name = QStringLiteral("Discover Weekly");
    result.kind = QStringLiteral("discover-weekly");

    QSet<QString> heardKeys;
    for (const Track &track : inputs.history)
        heardKeys.insert(trackKey(track));
    for (const TopTrack &entry : inputs.topTracksAllTime)
        heardKeys.insert(trackKey(entry.track));

    const QSet<QString> topArtists = topArtistKeys(inputs.topArtists30d);
    QSet<QString> libraryKeys;
    for (const Track &track : inputs.libraryTracks)
        libraryKeys.insert(trackKey(track));
    // Demo-catalog-only tracks (the built-in sample catalog) often don't
    // resolve to anything playable: rank them last behind any track the
    // user has actually heard, liked, or where real API results exist.
    QSet<QString> catalogOnlyKeys;
    for (const Track &track : inputs.catalogTracks) {
        const QString key = trackKey(track);
        if (!heardKeys.contains(key) && !libraryKeys.contains(key))
            catalogOnlyKeys.insert(key);
    }
    const TasteProfile profile = buildTasteProfile(inputs);
    QVector<QPair<Track, int>> scored;
    int rank = 0;
    for (const Track &candidate : candidatePool(inputs)) {
        const int candidateRank = rank++;
        if (heardKeys.contains(trackKey(candidate)) || !eligibleAll(candidate, inputs.prefs))
            continue;
        int score = qMax(0, 15 - candidateRank);
        if (topArtists.contains(norm(candidate.artist)))
            score += 40;
        // Own-library tracks are playable; catalog-only discovery is
        // the fallback, not the lead.
        if (inputs.prefs.likedTrackKeys.contains(trackKey(candidate)))
            score += 10;
        if (libraryKeys.contains(trackKey(candidate)))
            score += 25;
        if (catalogOnlyKeys.contains(trackKey(candidate)))
            score -= 30;
        score += inputs.prefs.bonusByKey.value(trackKey(candidate), 0);
        if (candidate.durationSec >= 150 && candidate.durationSec <= 300)
            score += 12;
        score += profileBonus(candidate, inputs, profile);
        scored.append({candidate, score});
    }
    pickGreedy(scored, result.tracks, limit);

    // Familiar favorites backfill (a brand-new user has no "unheard"
    // candidates, and even a veteran's fresh pool can run dry).
    if (static_cast<int>(result.tracks.size()) < limit) {
        QSet<QString> included;
        for (const Track &track : result.tracks)
            included.insert(trackKey(track));
        QVector<QPair<Track, int>> backfill;
        for (const TopTrack &entry : inputs.topTracks30d) {
            if (!eligibleAll(entry.track, inputs.prefs)
                || included.contains(trackKey(entry.track)))
                continue;
            included.insert(trackKey(entry.track));
            backfill.append({entry.track, entry.plays});
        }
        pickGreedy(backfill, result.tracks, limit);
    }
    return result;
}

GeneratedPlaylist buildDailyMix(const PersonalizationInputs &inputs, int limit)
{
    GeneratedPlaylist result;
    result.name = QStringLiteral("Daily Mix");
    result.kind = QStringLiteral("daily-mix");

    // One focus artist per day, rotating deterministically through the
    // recent top artists (falling back to history/catalog artists).
    QString focusArtist;
    if (!inputs.topArtists30d.isEmpty()) {
        const QDate date = QDateTime::fromSecsSinceEpoch(inputs.nowSecs).date();
        const int index = date.dayOfYear()
            % static_cast<int>(qMin<qint64>(inputs.topArtists30d.size(), 5));
        focusArtist = inputs.topArtists30d.at(index).name;
    }
    if (focusArtist.isEmpty() && !inputs.history.isEmpty())
        focusArtist = inputs.history.first().artist;
    if (focusArtist.isEmpty()) {
        const QVector<Track> pool = candidatePool(inputs);
        if (!pool.isEmpty())
            focusArtist = pool.first().artist;
    }
    if (focusArtist.isEmpty())
        return result;

    Track seed;
    seed.artist = focusArtist;
    // Seed track for context: the focus artist's top track if we have one.
    for (const TopTrack &entry : inputs.topTracksAllTime) {
        if (norm(entry.track.artist) == norm(focusArtist)) {
            seed = entry.track;
            break;
        }
    }
    result.tracks = buildTrackRadio(seed, candidatePool(inputs), inputs.prefs, limit);
    return result;
}

QString daylistName(int hourOfDay)
{
    if (hourOfDay >= 5 && hourOfDay < 11)
        return QStringLiteral("Daylist: Morning Acoustic");
    if (hourOfDay >= 11 && hourOfDay < 17)
        return QStringLiteral("Daylist: Daylight Drive");
    if (hourOfDay >= 17 && hourOfDay < 22)
        return QStringLiteral("Daylist: Evening Unwind");
    return QStringLiteral("Daylist: Night Frequencies");
}

GeneratedPlaylist buildDaylist(const PersonalizationInputs &inputs, int hourOfDay, int limit)
{
    GeneratedPlaylist result;
    result.name = daylistName(hourOfDay);
    result.kind = QStringLiteral("daylist");

    QStringList keywords;
    if (hourOfDay >= 5 && hourOfDay < 11)
        keywords = {QStringLiteral("acoustic"), QStringLiteral("folk"), QStringLiteral("soft"),
                    QStringLiteral("morning"), QStringLiteral("chill")};
    else if (hourOfDay >= 11 && hourOfDay < 17)
        keywords = {QStringLiteral("upbeat"), QStringLiteral("pop"), QStringLiteral("drive"),
                    QStringLiteral("energy"), QStringLiteral("happy")};
    else if (hourOfDay >= 17 && hourOfDay < 22)
        keywords = {QStringLiteral("chill"), QStringLiteral("evening"), QStringLiteral("soul"),
                    QStringLiteral("unwind"), QStringLiteral("smooth")};
    else
        keywords = {QStringLiteral("night"), QStringLiteral("ambient"), QStringLiteral("chill"),
                    QStringLiteral("sleep"), QStringLiteral("lofi")};

    const QSet<QString> topArtists = topArtistKeys(inputs.topArtists30d);
    QSet<QString> libraryKeys;
    for (const Track &track : inputs.libraryTracks)
        libraryKeys.insert(trackKey(track));
    QSet<QString> historyKeys;
    for (const Track &track : inputs.history)
        historyKeys.insert(trackKey(track));
    const TasteProfile profile = buildTasteProfile(inputs);
    QVector<QPair<Track, int>> scored;
    int rank = 0;
    for (const Track &candidate : candidatePool(inputs)) {
        const int candidateRank = rank++;
        if (!eligibleAll(candidate, inputs.prefs))
            continue;
        int score = qMax(0, 15 - candidateRank);
        const QString haystack = norm(candidate.genre + QLatin1Char(' ') + candidate.album
                                     + QLatin1Char(' ') + candidate.title);
        for (const QString &keyword : keywords) {
            if (haystack.contains(keyword))
                score += 25;
        }
        if (topArtists.contains(norm(candidate.artist)))
            score += 20;
        // Own history/library tracks are playable; catalog keyword
        // matches alone must not outrank them.
        int sourceBonus = 0;
        if (historyKeys.contains(trackKey(candidate)))
            sourceBonus += 20;
        if (libraryKeys.contains(trackKey(candidate)))
            sourceBonus += 30;
        score += qMin(sourceBonus, 35);
        if (!historyKeys.contains(trackKey(candidate))
            && !libraryKeys.contains(trackKey(candidate)))
            score -= 20; // catalog-only: demo entries often don't resolve
        if (inputs.prefs.likedTrackKeys.contains(trackKey(candidate)))
            score += 10;
        score += inputs.prefs.bonusByKey.value(trackKey(candidate), 0);
        score += profileBonus(candidate, inputs, profile);
        scored.append({candidate, score});
    }
    pickGreedy(scored, result.tracks, limit);
    return result;
}

QVector<Track> buildSmartPlaylist(const SmartRule &rule, const PersonalizationInputs &inputs,
                                  int limit)
{
    QVector<Track> result;
    QSet<QString> included;

    // Stats matches first, most-played first.
    QVector<TopTrack> matches;
    for (const TopTrack &entry : inputs.topTracksAllTime) {
        if (entry.listenedSec < rule.minListenedSec)
            continue;
        const qint64 ageDays = inputs.nowSecs > 0 && entry.lastPlayed > 0
            ? (inputs.nowSecs - entry.lastPlayed) / 86400
            : 0;
        if (rule.minAgeDays > 0 && ageDays < rule.minAgeDays)
            continue;
        if (rule.maxAgeDays > 0 && ageDays > rule.maxAgeDays)
            continue;
        if (rule.likedOnly && !inputs.prefs.likedTrackKeys.contains(trackKey(entry.track)))
            continue;
        if (!eligibleAll(entry.track, inputs.prefs))
            continue;
        matches.append(entry);
    }
    std::sort(matches.begin(), matches.end(), [](const TopTrack &a, const TopTrack &b) {
        if (a.plays != b.plays)
            return a.plays > b.plays;
        return a.listenedSec > b.listenedSec;
    });
    for (const TopTrack &entry : matches) {
        if (static_cast<int>(result.size()) >= limit)
            break;
        const QString key = trackKey(entry.track);
        if (!included.contains(key)) {
            included.insert(key);
            result.append(entry.track);
        }
    }

    // Library fill so the playlist stays useful for sparse stats.
    // Windowed rules stay exact (library tracks have no listened-age
    // data to check against the window); liked-only rules always fill.
    const bool allowFill = rule.likedOnly || (rule.minAgeDays == 0 && rule.maxAgeDays == 0);
    for (const Track &track : allowFill ? inputs.libraryTracks : QVector<Track>{}) {
        if (static_cast<int>(result.size()) >= limit)
            break;
        if (rule.likedOnly && !inputs.prefs.likedTrackKeys.contains(trackKey(track)))
            continue;
        if (!eligibleAll(track, inputs.prefs) || included.contains(trackKey(track)))
            continue;
        included.insert(trackKey(track));
        result.append(track);
    }
    return result;
}

bool personalMixIsStale(const QString &kind, qint64 generatedAt, qint64 nowSecs)
{
    if (generatedAt <= 0)
        return true;
    const qint64 age = nowSecs - generatedAt;
    if (kind == QStringLiteral("daily-mix")) {
        return QDateTime::fromSecsSinceEpoch(generatedAt).date()
            != QDateTime::fromSecsSinceEpoch(nowSecs).date();
    }
    if (kind == QStringLiteral("daylist"))
        return age > 6 * 60 * 60;
    return age > 7 * 86400;
}

} // namespace moodify
