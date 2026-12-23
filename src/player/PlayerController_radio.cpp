#include "PlayerController.h"

#include "ListeningStats.h"
#include "LocalLibrary.h"
#include "SampleData.h"
#include "TrackRegistry.h"
#include "YtDlp.h"

#include <QSettings>

namespace moodify {
namespace {

// Track-menu radio and "Play next" (see PlayerController_radio.cpp in the
// split-file layout): local candidates are scored instantly by
// RadioBuilder, then a follow-up search on the controller's own YtDlp
// extends the queue asynchronously.

QSet<QString> keySet(const QVector<Track> &tracks)
{
    QSet<QString> keys;
    for (const Track &track : tracks)
        keys.insert(trackKey(track));
    return keys;
}

} // namespace

QVector<Track> PlayerController::radioCandidates(const Track &seed) const
{
    QVector<Track> out;
    QSet<QString> seen;
    const auto addAll = [&out, &seen](const QVector<Track> &tracks) {
        for (const Track &track : tracks) {
            if (track.title.trimmed().isEmpty())
                continue;
            const QString key = trackKey(track);
            if (!seen.contains(key)) {
                seen.insert(key);
                out.append(track);
            }
        }
    };

    addAll(m_playback.queue());
    addAll(m_playHistory);
    TrackRegistry *registry = TrackRegistry::instance();
    addAll(registry->tracksByArtist(seed.artist));
    if (!seed.album.isEmpty())
        addAll(registry->tracksByAlbum(seed.album));
    addAll(SampleData::instance().tracks());
    if (m_stats) {
        QVector<Track> top;
        for (const TopTrack &entry : m_stats->topTracks(50))
            top.append(entry.track);
        addAll(top);
    }
    addAll(LocalLibrary::instance()->likedTracks());
    return out;
}

RadioPreferences PlayerController::radioPreferencesFor(const QVector<Track> &candidates) const
{
    RadioPreferences prefs;
    LocalLibrary *library = LocalLibrary::instance();
    prefs.hiddenTrackKeys = library->tasteFeedbackKeySet(TasteFeedbackKind::Hide);
    prefs.dislikedTrackKeys = library->tasteFeedbackKeySet(TasteFeedbackKind::Dislike);
    prefs.bannedArtistKeys = library->tasteFeedbackKeySet(TasteFeedbackKind::BanArtist);
    for (const Track &liked : library->likedTracks())
        prefs.likedTrackKeys.insert(trackKey(liked));
    prefs.offlineOnly =
        QSettings().value(QStringLiteral("moodify/offlineOnly"), false).toBool();
    if (m_stats && !candidates.isEmpty()) {
        const QVector<int> bonuses = m_stats->scoringBonuses(candidates);
        for (int i = 0; i < candidates.size() && i < bonuses.size(); ++i) {
            if (bonuses.at(i) != 0)
                prefs.bonusByKey.insert(trackKey(candidates.at(i)), bonuses.at(i));
        }
    }
    return prefs;
}

void PlayerController::playNext(const Track &track)
{
    if (track.title.trimmed().isEmpty())
        return;
    if (!hasTrack()) {
        playTrack(track, queue());
        return;
    }
    m_playback.insertNext(track);
    emit queueChanged();
    emit statusChanged(tr("Play next: %1 by %2").arg(track.title, track.artist));
}

void PlayerController::startRadio(const Track &seed)
{
    if (seed.title.trimmed().isEmpty() && seed.artist.trimmed().isEmpty())
        return;
    ++m_radioGeneration;
    m_radioPending = true;
    m_radioHasSeed = true;
    m_radioAlbum = false;
    m_radioSeed = seed;
    m_radioArtist = seed.artist;

    const QVector<Track> candidates = radioCandidates(seed);
    const RadioPreferences prefs = radioPreferencesFor(candidates);
    QVector<Track> radioQueue{seed};
    radioQueue += buildTrackRadio(seed, candidates, prefs, 24);
    TrackRegistry::instance()->remember(radioQueue);
    playTrack(seed, radioQueue);
    m_radioLoadGeneration = m_loadGeneration;
    emit statusChanged(tr("Radio: %1").arg(seed.artist.isEmpty() ? seed.title : seed.artist));

    const QString query = !seed.artist.isEmpty()
        ? QStringLiteral("%1 similar songs").arg(seed.artist)
        : QStringLiteral("%1 songs").arg(seed.title);
    m_radioSearcher->search(query, 20);
}

void PlayerController::startRadioForArtist(const QString &artist)
{
    if (artist.trimmed().isEmpty())
        return;
    ++m_radioGeneration;
    m_radioPending = true;
    m_radioHasSeed = false;
    m_radioAlbum = false;
    m_radioArtist = artist;
    m_radioStartedFromQueue = false;

    Track seed;
    seed.artist = artist;
    const QVector<Track> candidates = radioCandidates(seed);
    const RadioPreferences prefs = radioPreferencesFor(candidates);
    const QVector<Track> radioQueue = buildArtistRadio(artist, candidates, prefs, 25);

    if (!radioQueue.isEmpty()) {
        TrackRegistry::instance()->remember(radioQueue);
        playTrack(radioQueue.first(), radioQueue);
        m_radioStartedFromQueue = true;
        m_radioLoadGeneration = m_loadGeneration;
        m_radioSearcher->search(QStringLiteral("%1 top songs").arg(artist), 20);
    } else {
        m_radioLoadGeneration = m_loadGeneration;
        m_radioSearcher->search(QStringLiteral("%1 songs").arg(artist), 20);
    }
    emit statusChanged(tr("Artist radio: %1").arg(artist));
}

void PlayerController::startRadioForAlbum(const Track &seed)
{
    if (seed.title.trimmed().isEmpty() && seed.album.trimmed().isEmpty())
        return;
    ++m_radioGeneration;
    m_radioPending = true;
    m_radioHasSeed = true;
    m_radioAlbum = true;
    m_radioSeed = seed;
    m_radioArtist = seed.artist;

    const QVector<Track> candidates = radioCandidates(seed);
    const RadioPreferences prefs = radioPreferencesFor(candidates);
    QVector<Track> radioQueue = buildAlbumRadio(seed, candidates, prefs, 25);
    // The clicked representative leads, followed by the album in order.
    QVector<Track> withoutSeed;
    for (const Track &track : radioQueue) {
        if (trackKey(track) != trackKey(seed))
            withoutSeed.append(track);
    }
    radioQueue = QVector<Track>{seed} + withoutSeed;
    TrackRegistry::instance()->remember(radioQueue);
    playTrack(seed, radioQueue);
    m_radioLoadGeneration = m_loadGeneration;
    emit statusChanged(tr("Album radio: %1")
                           .arg(seed.album.isEmpty() ? seed.title : seed.album));

    const QString query = !seed.album.isEmpty()
        ? QStringLiteral("%1 %2 songs").arg(seed.artist, seed.album)
        : QStringLiteral("%1 similar songs").arg(seed.artist);
    m_radioSearcher->search(query, 20);
}

void PlayerController::onRadioSearchFinished(const QVector<Track> &tracks)
{
    if (!m_radioPending)
        return;
    m_radioPending = false;
    const RadioPreferences prefs = radioPreferencesFor(tracks);

    if (m_radioHasSeed) {
        if (m_playback.indexOfTrack(m_radioSeed) < 0)
            return; // user replaced the queue meanwhile
        QVector<Track> scored = m_radioAlbum
            ? buildAlbumRadio(m_radioSeed, tracks, prefs, 15)
            : buildTrackRadio(m_radioSeed, tracks, prefs, 15);
        const QSet<QString> queued = keySet(m_playback.queue());
        const QSet<QString> recent(m_recentKeys.begin(), m_recentKeys.end());
        QVector<Track> fresh;
        for (const Track &track : scored) {
            const QString key = trackKey(track);
            if (!queued.contains(key) && !recent.contains(key))
                fresh.append(track);
        }
        if (!fresh.isEmpty()) {
            m_playback.appendTracks(fresh);
            TrackRegistry::instance()->remember(fresh);
            emit queueChanged();
            emit statusChanged(tr("Radio extended with similar songs"));
            schedulePrefetch();
        }
        return;
    }

    // Artist radio with no local seed: only adopt the search results if
    // nothing else was started meanwhile.
    if (m_loadGeneration != m_radioLoadGeneration)
        return;
    QVector<Track> radioQueue = buildArtistRadio(m_radioArtist, tracks, prefs, 25);
    const QSet<QString> recent(m_recentKeys.begin(), m_recentKeys.end());
    const QSet<QString> queued =
        m_radioStartedFromQueue ? keySet(m_playback.queue()) : QSet<QString>();
    QVector<Track> fresh;
    for (const Track &track : radioQueue) {
        const QString key = trackKey(track);
        if (!recent.contains(key) && !queued.contains(key))
            fresh.append(track);
    }
    if (fresh.isEmpty())
        return;
    TrackRegistry::instance()->remember(fresh);
    if (m_radioStartedFromQueue) {
        m_playback.appendTracks(fresh);
        emit queueChanged();
        schedulePrefetch();
    } else {
        playTrack(fresh.first(), fresh);
    }
    emit statusChanged(tr("Artist radio: %1").arg(m_radioArtist));
}

void PlayerController::onRadioSearchFailed(const QString &error)
{
    if (!m_radioPending)
        return;
    m_radioPending = false;
    qWarning() << "Radio search failed:" << error.simplified();
    if (!m_radioHasSeed && !hasTrack())
        emit statusChanged(tr("Artist radio: no songs found for %1").arg(m_radioArtist));
}

} // namespace moodify
