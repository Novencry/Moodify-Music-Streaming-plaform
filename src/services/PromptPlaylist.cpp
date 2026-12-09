#include "PromptPlaylist.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace moodify {
namespace {

QString norm(const QString &text)
{
    return text.simplified().toLower();
}

struct MoodProfile {
    QStringList triggerWords;
    QStringList genreKeywords;
};

const QVector<MoodProfile> &moodProfiles()
{
    static const QVector<MoodProfile> profiles = {
        {{QStringLiteral("rain"), QStringLiteral("rainy"), QStringLiteral("sad"),
          QStringLiteral("melancholy"), QStringLiteral("blue"), QStringLiteral("down"),
          QStringLiteral("cry"), QStringLiteral("tears"), QStringLiteral("heartbreak")},
         {QStringLiteral("soul"), QStringLiteral("acoustic"), QStringLiteral("ballad"),
          QStringLiteral("jazz"), QStringLiteral("blues"), QStringLiteral("folk")}},
        {{QStringLiteral("drive"), QStringLiteral("road"), QStringLiteral("highway"),
          QStringLiteral("cruise"), QStringLiteral("summer")},
         {QStringLiteral("rock"), QStringLiteral("pop"), QStringLiteral("indie"),
          QStringLiteral("alt")}},
        {{QStringLiteral("workout"), QStringLiteral("gym"), QStringLiteral("run"),
          QStringLiteral("running"), QStringLiteral("energy"), QStringLiteral("power"),
          QStringLiteral("beast")},
         {QStringLiteral("electronic"), QStringLiteral("dance"), QStringLiteral("metal"),
          QStringLiteral("hip-hop"), QStringLiteral("rap")}},
        {{QStringLiteral("focus"), QStringLiteral("study"), QStringLiteral("concentrate"),
          QStringLiteral("deep work")},
         {QStringLiteral("ambient"), QStringLiteral("classical"), QStringLiteral("lofi"),
          QStringLiteral("jazz"), QStringLiteral("instrumental")}},
        {{QStringLiteral("party"), QStringLiteral("dance"), QStringLiteral("club")},
         {QStringLiteral("dance"), QStringLiteral("electronic"), QStringLiteral("pop"),
          QStringLiteral("funk")}},
        {{QStringLiteral("sleep"), QStringLiteral("night"), QStringLiteral("calm"),
          QStringLiteral("dream"), QStringLiteral("bedtime")},
         {QStringLiteral("ambient"), QStringLiteral("chill"), QStringLiteral("lofi"),
          QStringLiteral("acoustic")}},
        {{QStringLiteral("happy"), QStringLiteral("sunny"), QStringLiteral("sunshine"),
          QStringLiteral("joyful"), QStringLiteral("cheerful")},
         {QStringLiteral("pop"), QStringLiteral("indie"), QStringLiteral("funk"),
          QStringLiteral("soul")}},
        {{QStringLiteral("love"), QStringLiteral("romantic"), QStringLiteral("wedding")},
         {QStringLiteral("soul"), QStringLiteral("rnb"), QStringLiteral("ballad")}},
        {{QStringLiteral("angry"), QStringLiteral("rage"), QStringLiteral("aggressive"),
          QStringLiteral("hardcore")},
         {QStringLiteral("metal"), QStringLiteral("rock"), QStringLiteral("punk"),
          QStringLiteral("hardcore")}},
        {{QStringLiteral("morning"), QStringLiteral("wake up")},
         {QStringLiteral("acoustic"), QStringLiteral("folk"), QStringLiteral("indie")}},
    };
    return profiles;
}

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

} // namespace

QVector<Track> buildPromptPlaylist(const QString &prompt, const PersonalizationInputs &inputs,
                                   int limit)
{
    return buildPromptPlaylist(prompt, inputs, PromptPlan{}, limit);
}

QVector<Track> buildPromptPlaylist(const QString &prompt, const PersonalizationInputs &inputs,
                                   const PromptPlan &externalPlan, int limit)
{
    const QString lowered = norm(prompt);

    QStringList genreKeywords;
    for (const MoodProfile &profile : moodProfiles()) {
        for (const QString &trigger : profile.triggerWords) {
            if (lowered.contains(trigger)) {
                for (const QString &keyword : profile.genreKeywords) {
                    if (!genreKeywords.contains(keyword))
                        genreKeywords.append(keyword);
                }
                break;
            }
        }
    }

    // Externally supplied plan (cloud AI): its keywords are boosts on
    // top of the local profiles, never a replacement for eligibility.
    QSet<QString> externalArtists;
    for (const QString &keyword : externalPlan.genreKeywords) {
        const QString normalized = norm(keyword);
        if (!normalized.isEmpty() && normalized.size() <= 60
            && !genreKeywords.contains(normalized))
            genreKeywords.append(normalized);
    }
    for (const QString &artist : externalPlan.artists) {
        const QString normalized = norm(artist);
        if (!normalized.isEmpty())
            externalArtists.insert(normalized);
    }

    // Candidate pool (same gathering order as the mix builders).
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

    // Direct genre mentions ("play me some jazz") boost that genre too.
    QSet<QString> poolGenres;
    for (const Track &track : pool) {
        if (!track.genre.trimmed().isEmpty())
            poolGenres.insert(norm(track.genre));
    }
    for (const QString &genre : poolGenres) {
        if (genre.isEmpty() || genreKeywords.contains(genre))
            continue;
        // Whole-genre mention ("soul ballad") or a constituent word of
        // it ("metal" for "metal electronic") both count.
        bool mentioned = lowered.contains(genre);
        if (!mentioned) {
            const QStringList tokens = genre.split(QRegularExpression(QStringLiteral("[^a-z0-9]+")));
            for (const QString &token : tokens) {
                if (token.size() >= 3 && lowered.contains(token)) {
                    mentioned = true;
                    break;
                }
            }
        }
        if (mentioned)
            genreKeywords.append(genre);
    }

    QSet<QString> topArtists;
    for (const TopArtist &artist : inputs.topArtists30d)
        topArtists.insert(norm(artist.name));

    // Playability beats genre matching: tracks from the user's own
    // history/library resolve and play, while catalog-only matches may
    // not exist on any backend (demo catalog entries in particular).
    QSet<QString> historyKeys;
    for (const Track &track : inputs.history)
        historyKeys.insert(trackKey(track));
    QSet<QString> libraryKeys;
    for (const Track &track : inputs.libraryTracks)
        libraryKeys.insert(trackKey(track));

    struct Scored {
        Track track;
        int score = 0;
        int order = 0;
    };
    QVector<Scored> scored;
    int rank = 0;
    for (const Track &candidate : pool) {
        const int candidateRank = rank++;
        if (!eligibleAll(candidate, inputs.prefs))
            continue;
        int score = qMax(0, 15 - candidateRank);
        const QString haystack = norm(candidate.genre + QLatin1Char(' ') + candidate.album
                                     + QLatin1Char(' ') + candidate.title);
        for (const QString &keyword : genreKeywords) {
            if (haystack.contains(keyword))
                score += 25;
        }
        if (score > 60)
            score = 60;
        // A named artist in the prompt is the strongest signal there is;
        // an artist from the external (cloud AI) plan counts the same way.
        const QString artistNorm = norm(candidate.artist);
        if (!artistNorm.isEmpty()
            && (lowered.contains(artistNorm) || externalArtists.contains(artistNorm)))
            score += 60;
        if (topArtists.contains(artistNorm))
            score += 20;
        int sourceBonus = 0;
        if (historyKeys.contains(trackKey(candidate)))
            sourceBonus += 20;
        if (libraryKeys.contains(trackKey(candidate)))
            sourceBonus += 30;
        score += qMin(sourceBonus, 35);
        if (!historyKeys.contains(trackKey(candidate))
            && !libraryKeys.contains(trackKey(candidate)))
            score -= 20; // catalog-only demo tracks often don't resolve
        if (inputs.prefs.likedTrackKeys.contains(trackKey(candidate)))
            score += 10;
        score += inputs.prefs.bonusByKey.value(trackKey(candidate), 0);
        if (candidate.durationSec >= 150 && candidate.durationSec <= 300)
            score += 12;
        scored.append({candidate, score, candidateRank});
    }

    // Greedy artist-diverse pick (same penalties as radio/mixes).
    QVector<Track> result;
    QHash<QString, int> artistCounts;
    QString previous;
    while (!scored.isEmpty() && static_cast<int>(result.size()) < limit) {
        int bestIndex = -1;
        int bestScore = -1000000;
        for (int i = 0; i < scored.size(); ++i) {
            int adjusted = scored.at(i).score;
            const QString artist = norm(scored.at(i).track.artist);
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
        const Track chosen = scored.takeAt(bestIndex).track;
        previous = norm(chosen.artist);
        artistCounts[previous] += 1;
        result.append(chosen);
    }
    return result;
}

} // namespace moodify
