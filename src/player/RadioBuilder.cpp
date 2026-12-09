#include "RadioBuilder.h"

namespace moodify {
namespace {

QString norm(const QString &text)
{
    return text.simplified().toLower();
}

bool tasteEligibleInner(const Track &candidate, const RadioPreferences &prefs)
{
    const QString key = trackKey(candidate);
    if (prefs.hiddenTrackKeys.contains(key) || prefs.dislikedTrackKeys.contains(key))
        return false;
    if (!norm(candidate.artist).isEmpty() && prefs.bannedArtistKeys.contains(norm(candidate.artist)))
        return false;
    return true;
}

bool eligible(const Track &candidate, const RadioPreferences &prefs)
{
    if (candidate.title.trimmed().isEmpty())
        return false;
    if (!tasteEligibleInner(candidate, prefs))
        return false;
    if (prefs.offlineOnly && candidate.localFile.isEmpty())
        return false;
    if (candidate.durationSec > 0 && (candidate.durationSec < 45 || candidate.durationSec > 900))
        return false;
    return true;
}

struct ScoredCandidate {
    Track track;
    int score = 0;
    int order = 0;
};

// Greedy selection with the same artist-diversity penalties as autoplay:
// avoid the previous artist twice in a row and cap per-artist repeats.
void pickGreedy(QVector<ScoredCandidate> &pool, QVector<Track> &result, int limit,
                const QString &previousArtist)
{
    QHash<QString, int> artistCounts;
    QString previous = previousArtist;
    while (!pool.isEmpty() && result.size() < limit) {
        int bestIndex = -1;
        int bestScore = -1000000;
        for (int i = 0; i < pool.size(); ++i) {
            int adjusted = pool.at(i).score;
            const QString artist = norm(pool.at(i).track.artist);
            if (!artist.isEmpty() && artist == previous)
                adjusted -= 30;
            if (artistCounts.value(artist) >= 2)
                adjusted -= 20;
            if (adjusted > bestScore || (adjusted == bestScore && bestIndex >= 0
                                         && pool.at(i).order < pool.at(bestIndex).order)) {
                bestScore = adjusted;
                bestIndex = i;
            }
        }
        if (bestIndex < 0)
            break;
        const ScoredCandidate chosen = pool.takeAt(bestIndex);
        previous = norm(chosen.track.artist);
        artistCounts[previous] += 1;
        result.append(chosen.track);
    }
}

QVector<ScoredCandidate> scoreCandidates(const Track &seed, const QVector<Track> &candidates,
                                         const RadioPreferences &prefs,
                                         const QSet<QString> &excludeKeys)
{
    const QString seedArtist = norm(seed.artist);
    const QString seedAlbum = norm(seed.album);
    const QString seedGenre = norm(seed.genre);
    QVector<ScoredCandidate> pool;
    QSet<QString> seen;
    int order = 0;
    for (const Track &source : candidates) {
        const int rank = order++;
        Track candidate = source;
        if (candidate.title.trimmed().isEmpty())
            continue;
        const QString key = trackKey(candidate);
        if (seen.contains(key) || excludeKeys.contains(key))
            continue;
        seen.insert(key);
        if (!eligible(candidate, prefs))
            continue;
        ensureDisplayData(candidate);

        int score = qMax(0, 15 - rank);
        const QString candidateArtist = norm(candidate.artist);
        if (!seedArtist.isEmpty() && !candidateArtist.isEmpty()) {
            if (candidateArtist == seedArtist)
                score += 40;
            else if (candidateArtist.contains(seedArtist) || seedArtist.contains(candidateArtist))
                score += 25;
        }
        if (!seedAlbum.isEmpty() && norm(candidate.album) == seedAlbum)
            score += 30;
        if (!seedGenre.isEmpty() && norm(candidate.genre) == seedGenre)
            score += 15;
        if (prefs.likedTrackKeys.contains(key))
            score += 10;
        score += prefs.bonusByKey.value(key, 0);
        if (candidate.durationSec >= 150 && candidate.durationSec <= 300)
            score += 12;
        else if (candidate.durationSec >= 120 && candidate.durationSec <= 420)
            score += 6;
        pool.append({candidate, score, rank});
    }
    return pool;
}

} // namespace

bool tasteEligible(const Track &candidate, const RadioPreferences &prefs)
{
    return tasteEligibleInner(candidate, prefs);
}

QVector<Track> buildTrackRadio(const Track &seed, const QVector<Track> &candidates,
                               const RadioPreferences &prefs, int limit)
{
    QVector<Track> result;
    QSet<QString> exclude;
    exclude.insert(trackKey(seed));
    QVector<ScoredCandidate> pool = scoreCandidates(seed, candidates, prefs, exclude);
    pickGreedy(pool, result, qMax(0, limit), norm(seed.artist));
    return result;
}

QVector<Track> buildArtistRadio(const QString &artist, const QVector<Track> &candidates,
                                const RadioPreferences &prefs, int limit)
{
    Track seed;
    seed.artist = artist;
    QVector<Track> result;
    QVector<ScoredCandidate> pool = scoreCandidates(seed, candidates, prefs, {});
    pickGreedy(pool, result, qMax(0, limit), norm(artist));
    return result;
}

QVector<Track> buildAlbumRadio(const Track &seed, const QVector<Track> &candidates,
                               const RadioPreferences &prefs, int limit)
{
    QVector<Track> result;
    const QString seedAlbum = norm(seed.album);
    const QString seedArtist = norm(seed.artist);
    QSet<QString> seen;
    // Album tracks first, in candidate order (the album's own sequencing
    // as gathered), then greedy similar fill.
    for (const Track &candidate : candidates) {
        if (static_cast<int>(result.size()) >= limit)
            break;
        if (seedAlbum.isEmpty() || norm(candidate.album) != seedAlbum)
            continue;
        if (!seedArtist.isEmpty() && !norm(candidate.artist).isEmpty()
            && norm(candidate.artist) != seedArtist)
            continue;
        if (!eligible(candidate, prefs))
            continue;
        const QString key = trackKey(candidate);
        if (seen.contains(key))
            continue;
        seen.insert(key);
        Track track = candidate;
        ensureDisplayData(track);
        result.append(track);
    }
    if (static_cast<int>(result.size()) < limit) {
        QSet<QString> exclude = seen;
        QVector<ScoredCandidate> pool = scoreCandidates(seed, candidates, prefs, exclude);
        const QString previous = result.isEmpty() ? seedArtist : norm(result.last().artist);
        pickGreedy(pool, result, qMax(0, limit), previous);
    }
    return result;
}

} // namespace moodify
