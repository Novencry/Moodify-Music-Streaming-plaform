#include "TopMixes.h"

#include <QCoreApplication>
#include <QSet>

#include <algorithm>

namespace moodify {
namespace {

constexpr int kMinMixTracks = 8;
constexpr int kFavoritePool = 20;

struct Candidate {
    Track track;
    int score = 0;
};

class MixPool
{
public:
    explicit MixPool(const RadioPreferences &prefs)
        : m_prefs(prefs)
    {
    }

    void add(Track track, int score)
    {
        const QString key = trackKey(track).toLower();
        if (track.title.trimmed().isEmpty() || m_seen.contains(key) || !tasteEligible(track, m_prefs))
            return;
        if (m_prefs.offlineOnly && track.localFile.isEmpty())
            return;
        if (track.durationSec > 0 && (track.durationSec < 45 || track.durationSec > 900))
            return;
        m_seen.insert(key);
        ensureDisplayData(track);
        score += qBound(-20, m_prefs.bonusByKey.value(trackKey(track), 0), 20);
        m_candidates.append({track, score});
    }

    // Best first, but the same artist does not follow itself while
    // anything close is left.
    QVector<Track> take(int limit)
    {
        QVector<Track> result;
        QHash<QString, int> used;
        QString previous;
        while (!m_candidates.isEmpty() && result.size() < limit) {
            int best = 0;
            int bestScore = -1000000;
            for (int i = 0; i < m_candidates.size(); ++i) {
                const QString artist = artistKey(leadArtist(m_candidates.at(i).track.artist));
                const int score = m_candidates.at(i).score - (artist == previous ? 40 : 0) - 3 * used.value(artist);
                if (score > bestScore) {
                    bestScore = score;
                    best = i;
                }
            }
            const Track track = m_candidates.takeAt(best).track;
            previous = artistKey(leadArtist(track.artist));
            ++used[previous];
            result.append(track);
        }
        return result;
    }

private:
    const RadioPreferences &m_prefs;
    QSet<QString> m_seen;
    QVector<Candidate> m_candidates;
};

// Songs the listener already knows. The demo catalog is not among them.
QVector<Track> knownTracks(const PersonalizationInputs &inputs)
{
    QVector<Track> known;
    for (const TopTrack &entry : inputs.topTracks30d)
        known.append(entry.track);
    for (const TopTrack &entry : inputs.topTracksAllTime)
        known.append(entry.track);
    return known + inputs.libraryTracks + inputs.history;
}

} // namespace

QString leadArtist(const QString &credit)
{
    const QString name = credit.simplified();
    const int comma = int(name.indexOf(QLatin1String(", ")));
    if (comma <= 0)
        return name;
    // "Tyler, The Creator" is one name.
    const int next = int(name.indexOf(QLatin1String(", "), comma + 2));
    return name.mid(comma + 2).startsWith(QLatin1String("The Creator"), Qt::CaseInsensitive) ? name.left(next)
                                                                                           : name.left(comma);
}

QString artistKey(const QString &name)
{
    return name.simplified().toLower();
}

QStringList favoriteArtists(const PersonalizationInputs &inputs, int limit)
{
    QStringList names; // in first-seen order, which breaks ties
    QHash<QString, int> plays;
    const auto count = [&](const QVector<TopTrack> &tracks, int weight) {
        for (const TopTrack &entry : tracks) {
            const QString name = leadArtist(entry.track.artist);
            const QString key = artistKey(name);
            if (key.isEmpty() || inputs.prefs.bannedArtistKeys.contains(key))
                continue;
            if (!plays.contains(key))
                names.append(name);
            plays[key] += weight * entry.plays;
        }
    };
    count(inputs.topTracks30d, 3);
    count(inputs.topTracksAllTime, 1);
    std::stable_sort(names.begin(), names.end(), [&plays](const QString &a, const QString &b) {
        return plays.value(artistKey(a)) > plays.value(artistKey(b));
    });
    return names.mid(0, limit);
}

QString genreLabel(const QString &catalogGenre)
{
    const QString genre = catalogGenre.simplified();
    if (genre.startsWith(QLatin1String("Hip-Hop")))
        return QStringLiteral("Hip Hop");
    if (genre.startsWith(QLatin1String("Alternative")))
        return QStringLiteral("Indie");
    return genre.section(QLatin1Char('/'), 0, 0).trimmed();
}

QVector<TopMix> buildTopMixes(const PersonalizationInputs &inputs,
                              const QHash<QString, ArtistFacts> &facts, int artistMixes,
                              int genreMixes, int tracksPerMix)
{
    const QStringList favorites = favoriteArtists(inputs, kFavoritePool);
    const QVector<Track> known = knownTracks(inputs);
    QVector<TopMix> mixes;
    QSet<QString> covers;

    for (const QString &name : favorites) {
        if (mixes.size() >= artistMixes)
            break;
        const QString key = artistKey(name);
        const QVector<Track> related = facts.value(key).related;
        QSet<QString> similar{key};
        for (const Track &track : related)
            similar.insert(artistKey(leadArtist(track.artist)));

        MixPool pool(inputs.prefs);
        for (const Track &track : known) {
            const QString artist = artistKey(leadArtist(track.artist));
            if (similar.contains(artist))
                pool.add(track, artist == key ? 60 : 40);
        }
        for (const Track &track : related)
            pool.add(track, 40);
        TopMix mix{QCoreApplication::translate("HomePage", "%1 Mix").arg(name), name, pool.take(tracksPerMix)};
        if (mix.tracks.size() < kMinMixTracks)
            continue;
        covers.insert(key);
        mixes.append(mix);
    }

    QStringList genres; // favorites are ranked, so the first seen is the top genre
    QHash<QString, QStringList> artistsByGenre;
    for (const QString &name : favorites) {
        const QString genre = genreLabel(facts.value(artistKey(name)).genre);
        if (genre.isEmpty())
            continue;
        if (!artistsByGenre.contains(genre))
            genres.append(genre);
        artistsByGenre[genre].append(name);
    }
    int built = 0;
    for (const QString &genre : std::as_const(genres)) {
        const QStringList artists = artistsByGenre.value(genre);
        if (built >= genreMixes)
            break;
        if (artists.size() < 2)
            continue;
        QSet<QString> keys;
        for (const QString &name : artists)
            keys.insert(artistKey(name));

        MixPool pool(inputs.prefs);
        for (const Track &track : known) {
            if (keys.contains(artistKey(leadArtist(track.artist))))
                pool.add(track, 45);
        }
        for (const QString &name : artists) {
            for (const Track &track : facts.value(artistKey(name)).related)
                pool.add(track, 40);
        }
        TopMix mix{QCoreApplication::translate("HomePage", "%1 Mix").arg(genre), artists.first(),
                   pool.take(tracksPerMix)};
        if (mix.tracks.size() < kMinMixTracks)
            continue;
        for (const QString &name : artists) {
            if (!covers.contains(artistKey(name))) {
                mix.artist = name;
                break;
            }
        }
        covers.insert(artistKey(mix.artist));
        mixes.append(mix);
        ++built;
    }
    return mixes;
}

QString mixArtistsLine(const QVector<Track> &tracks, const QString &exceptArtist)
{
    QStringList names;
    QSet<QString> seen{artistKey(exceptArtist), QString()};
    for (const Track &track : tracks) {
        const QString name = leadArtist(track.artist);
        if (seen.contains(artistKey(name)))
            continue;
        seen.insert(artistKey(name));
        names.append(name);
        if (names.size() > 3)
            break;
    }
    if (names.size() > 3)
        return QCoreApplication::translate("HomePage", "%1 and more").arg(names.mid(0, 3).join(QStringLiteral(", ")));
    return names.join(QStringLiteral(", "));
}

} // namespace moodify
