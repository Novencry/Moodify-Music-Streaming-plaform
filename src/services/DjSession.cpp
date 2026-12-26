#include "DjSession.h"

#include "AppContext.h"
#include "AudioFeatures.h"
#include "DjNarration.h"
#include "ListeningStats.h"
#include "LocalLibrary.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "UserProfile.h"

#include <QDateTime>
#include <QLocale>
#include <QSettings>

#include <algorithm>

namespace moodify {
namespace {

QString norm(const QString &text)
{
    return text.simplified().toLower();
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

// Hour of an epoch instant in IP-geolocated local time: shifts the
// fixture epoch by the (IP offset − system offset) delta implied by
// djLocalNow(), keeping builders deterministic given their inputs.
int ipLocalHourFor(qint64 epochSecs)
{
    const qint64 delta = djLocalNow().toSecsSinceEpoch()
        - QDateTime::currentDateTime().toSecsSinceEpoch();
    return QDateTime::fromSecsSinceEpoch(epochSecs).addSecs(delta).time().hour();
}

struct Pool {
    QVector<Track> tracks;
    QSet<QString> used;
    const RadioPreferences *prefs = nullptr;

    bool usable(const Track &track) const
    {
        const QString key = trackKey(track);
        return !used.contains(key) && eligibleAll(track, *prefs);
    }
    QVector<Track> take(const QVector<Track> &candidates, int count)
    {
        QVector<Track> picked;
        for (const Track &track : candidates) {
            if (static_cast<int>(picked.size()) >= count)
                break;
            if (!usable(track))
                continue;
            used.insert(trackKey(track));
            picked.append(track);
        }
        return picked;
    }
};

} // namespace

QVector<DjSet> buildDjSets(const DjSessionInputs &inputs, int maxSets, int tracksPerSet)
{
    const PersonalizationInputs &in = inputs.personal;
    Pool pool;
    pool.prefs = &in.prefs;
    pool.used = inputs.excludeKeys;

    QVector<DjSet> candidates;

    // On repeat: this month's qualified top tracks, in play order.
    {
        QVector<Track> sorted;
        for (const TopTrack &entry : in.topTracks30d)
            sorted.append(entry.track);
        QVector<Track> picked = pool.take(sorted, tracksPerSet);
        if (picked.size() >= 3)
            candidates.append({QStringLiteral("On repeat"), QStringLiteral("on_repeat"), picked});
    }

    // Country hits: the top of the user's current country chart.
    if (!inputs.chartTracks.isEmpty()) {
        const QVector<Track> top =
            inputs.chartTracks.mid(0, qMin(10, inputs.chartTracks.size()));
        QVector<Track> picked = pool.take(top, tracksPerSet);
        if (picked.size() >= 3) {
            QString name = inputs.chartCountry.simplified();
            if (!name.isEmpty())
                name[0] = name[0].toUpper();
            candidates.append(
                {name.isEmpty() ? QStringLiteral("Country hits")
                                : QStringLiteral("%1 hits").arg(name),
                 QStringLiteral("country_hits"), picked});
        }
    }

    // Old favorites: played before (2+ times), untouched for 30+ days.
    {
        QVector<TopTrack> old;
        for (const TopTrack &entry : in.topTracksAllTime) {
            if (entry.plays >= 2 && entry.lastPlayed > 0
                && in.nowSecs - entry.lastPlayed > 30 * 86400)
                old.append(entry);
        }
        std::sort(old.begin(), old.end(),
                  [](const TopTrack &a, const TopTrack &b) { return a.plays > b.plays; });
        QVector<Track> sorted;
        for (const TopTrack &entry : old)
            sorted.append(entry.track);
        QVector<Track> picked = pool.take(sorted, tracksPerSet);
        if (picked.size() >= 3)
            candidates.append(
                {QStringLiteral("Old favorites"), QStringLiteral("throwbacks"), picked});
    }

    // Rising hits: the chart's lower half, climbing/emerging songs
    // below the top 15 that haven't saturated the chart yet.
    if (inputs.chartTracks.size() > 18) {
        const QVector<Track> rising = inputs.chartTracks.mid(15);
        QVector<Track> picked = pool.take(rising, tracksPerSet);
        if (picked.size() >= 3)
            candidates.append(
                {QStringLiteral("Rising hits"), QStringLiteral("rising_hits"), picked});
    }

    // Artist deep dive: lesser-played tracks by the current top artist.
    {
        QString focusArtist;
        if (!in.topArtists30d.isEmpty())
            focusArtist = in.topArtists30d.first().name;
        else if (!in.history.isEmpty())
            focusArtist = in.history.first().artist;
        if (!focusArtist.isEmpty()) {
            QHash<QString, int> playsByKey;
            for (const TopTrack &entry : in.topTracksAllTime)
                playsByKey.insert(trackKey(entry.track), entry.plays);
            QVector<Track> mine;
            const auto consider = [&mine, &focusArtist](const QVector<Track> &tracks) {
                for (const Track &track : tracks) {
                    if (norm(track.artist) == norm(focusArtist))
                        mine.append(track);
                }
            };
            // Real listening only: mining the sample/demo catalog here
            // made every session deep-dive the same demo artist.
            consider(in.libraryTracks);
            consider(in.history);
            std::stable_sort(mine.begin(), mine.end(),
                             [&playsByKey](const Track &a, const Track &b) {
                                 return playsByKey.value(trackKey(a), 0)
                                     < playsByKey.value(trackKey(b), 0);
                             });
            QVector<Track> picked = pool.take(mine, tracksPerSet);
            if (picked.size() >= 3)
                candidates.append({QStringLiteral("%1 deep dive").arg(focusArtist),
                                   QStringLiteral("artist_deep_dive"), picked});
        }
    }

    // New discoveries: unheard tracks by recently-loved artists.
    {
        const GeneratedPlaylist weekly = buildDiscoverWeekly(in, 12);
        QVector<Track> picked = pool.take(weekly.tracks, tracksPerSet);
        if (picked.size() >= 3)
            candidates.append({QStringLiteral("New discoveries"), QStringLiteral("new_discoveries"),
                               picked});
    }

    // Liked rewind: liked tracks not played in 30+ days (or never).
    {
        QHash<QString, qint64> lastPlayedByKey;
        for (const TopTrack &entry : in.topTracksAllTime)
            lastPlayedByKey.insert(trackKey(entry.track), entry.lastPlayed);
        QVector<Track> liked;
        for (const Track &track : in.libraryTracks) {
            if (!in.prefs.likedTrackKeys.contains(trackKey(track)))
                continue;
            const qint64 last = lastPlayedByKey.value(trackKey(track), 0);
            if (last == 0 || in.nowSecs - last > 30 * 86400)
                liked.append(track);
        }
        QVector<Track> picked = pool.take(liked, tracksPerSet);
        if (picked.size() >= 3)
            candidates.append({QStringLiteral("Liked rewind"), QStringLiteral("liked_rewind"), picked});
    }

    // Vibe: the daylist bucket for the current hour.
    {
        const int hour = ipLocalHourFor(in.nowSecs);
        const GeneratedPlaylist daylist = buildDaylist(in, hour, 12);
        QVector<Track> picked = pool.take(daylist.tracks, tracksPerSet);
        if (picked.size() >= 3)
            candidates.append({daylistName(hour), QStringLiteral("vibe"), picked});
    }

    // Fallback rotation from history when nothing grouped cleanly.
    if (candidates.isEmpty()) {
        QVector<Track> picked = pool.take(in.history, tracksPerSet);
        if (picked.size() >= 2)
            candidates.append({QStringLiteral("Your rotation"), QStringLiteral("on_repeat"), picked});
    }

    // Order by skip penalty (themes the user keeps resetting sink),
    // dropping themes skipped three or more times.
    std::stable_sort(candidates.begin(), candidates.end(),
                     [&inputs](const DjSet &a, const DjSet &b) {
                         return inputs.themeSkips.value(a.reasonTag, 0)
                             < inputs.themeSkips.value(b.reasonTag, 0);
                     });
    QVector<DjSet> result;
    for (const DjSet &set : candidates) {
        if (inputs.themeSkips.value(set.reasonTag, 0) >= 3)
            continue;
        if (static_cast<int>(result.size()) >= maxSets)
            break;
        result.append(set);
    }
    return result;
}

QVector<Track> buildDjQueue(const DjSessionInputs &inputs, const QVector<Track> &suggested,
                            QRandomGenerator &random, int limit)
{
    constexpr int kThemes = 8;
    constexpr int kTracksPerTheme = 10;
    QVector<Track> songs;
    Pool pool;
    pool.prefs = &inputs.personal.prefs;
    for (const DjSet &set : buildDjSets(inputs, kThemes, kTracksPerTheme))
        songs += pool.take(set.tracks, int(set.tracks.size()));
    songs += pool.take(suggested, int(suggested.size()));
    std::shuffle(songs.begin(), songs.end(), random);
    if (songs.size() > limit)
        songs.resize(limit);
    return songs;
}

QString djSetIntro(const DjSet &set, const PersonalizationInputs &inputs,
                   const QDateTime &localNow)
{
    const QString greeting = djGreeting(localNow, inputs.profileName);
    if (set.tracks.isEmpty())
        return greeting;

    const Track &first = set.tracks.first();
    const QString who = QStringLiteral("%1 by %2").arg(first.title, first.artist);

    if (set.reasonTag == QLatin1String("on_repeat")) {
        for (const TopTrack &entry : inputs.topTracks30d) {
            if (trackKey(entry.track) == trackKey(first) && entry.plays > 0)
                return QStringLiteral("%1. You've had %2 on repeat, %3 plays and counting. Here's more.")
                    .arg(greeting, who)
                    .arg(QLocale::system().toString(entry.plays));
        }
        return QStringLiteral("%1. What's been on repeat lately, starting with %2.")
            .arg(greeting, who);
    }
    if (set.reasonTag == QLatin1String("throwbacks"))
        return QStringLiteral("%1. Throwing it back to %2. You loved these once.")
            .arg(greeting, who);
    if (set.reasonTag == QLatin1String("artist_deep_dive"))
        return QStringLiteral("%1. Going deeper on %2, beyond the hits. First up: %3.")
            .arg(greeting, set.tracks.first().artist, who);
    if (set.reasonTag == QLatin1String("new_discoveries"))
        return QStringLiteral("%1. Some fresh finds from artists you love, starting with %2.")
            .arg(greeting, who);
    if (set.reasonTag == QLatin1String("rising_hits"))
        return QStringLiteral("%1. Some rising hits to watch, starting with %2.")
            .arg(greeting, who);
    if (set.reasonTag == QLatin1String("liked_rewind"))
        return QStringLiteral("%1. Rediscovering a liked favorite: %2.").arg(greeting, who);
    return QStringLiteral("%1. %2, starting with %3.")
        .arg(greeting, set.name, who);
}

PersonalizationInputs gatherPersonalizationInputs(AppContext &context)
{
    PersonalizationInputs inputs;
    inputs.nowSecs = QDateTime::currentDateTime().toSecsSinceEpoch();
    // Greeting personalization; displayName() falls back to the "You"
    // sentinel when unset, which reads wrong mid-greeting; treat as
    // no name.
    const QString profileName = context.userProfile.displayName();
    inputs.profileName = profileName == QLatin1String("You") ? QString() : profileName;

    ListeningStats *stats = context.playerController.listeningStats();
    if (stats) {
        inputs.topTracksAllTime = stats->topTracks(200, 0);
        inputs.topTracks30d = stats->topTracks(100, inputs.nowSecs - 30 * 86400);
        inputs.topArtists30d = stats->topArtists(20, inputs.nowSecs - 30 * 86400);
    }
    inputs.history = context.playerController.playHistory();

    inputs.libraryTracks = context.localLibrary.likedTracks();
    for (const LocalPlaylist &playlist : context.localLibrary.playlists()) {
        if (inputs.libraryTracks.size() >= 400)
            break;
        for (const Track &track : context.localLibrary.tracks(playlist.id)) {
            if (inputs.libraryTracks.size() >= 400)
                break;
            inputs.libraryTracks.append(track);
        }
    }
    inputs.catalogTracks = context.sampleData.tracks();
    inputs.audioFeatures = context.localLibrary.allAudioFeatures();

    // Cold-start features accrue in the background for local files we
    // have not analyzed yet (bounded, deduped by the scheduler).
    {
        QVector<Track> analyzable = inputs.libraryTracks;
        analyzable += inputs.history;
        scheduleAudioFeatureExtraction(context.localLibrary, analyzable);
    }

    LocalLibrary &library = context.localLibrary;
    const auto keySet = [&library](TasteFeedbackKind kind) {
        const QStringList keys = library.tasteFeedbackKeys(kind);
        return QSet<QString>(keys.begin(), keys.end());
    };
    inputs.prefs.hiddenTrackKeys = keySet(TasteFeedbackKind::Hide);
    inputs.prefs.dislikedTrackKeys = keySet(TasteFeedbackKind::Dislike);
    inputs.prefs.bannedArtistKeys = keySet(TasteFeedbackKind::BanArtist);
    for (const Track &liked : library.likedTracks())
        inputs.prefs.likedTrackKeys.insert(trackKey(liked));
    inputs.prefs.offlineOnly =
        QSettings().value(QStringLiteral("moodify/offlineOnly"), false).toBool();

    if (stats) {
        QVector<Track> pool = inputs.history;
        for (const TopTrack &entry : inputs.topTracksAllTime)
            pool.append(entry.track);
        pool += inputs.libraryTracks;
        pool += inputs.catalogTracks;
        const QVector<int> bonuses = stats->scoringBonuses(pool);
        for (int i = 0; i < pool.size() && i < bonuses.size(); ++i) {
            if (bonuses.at(i) != 0)
                inputs.prefs.bonusByKey.insert(trackKey(pool.at(i)), bonuses.at(i));
        }
    }
    return inputs;
}

} // namespace moodify
