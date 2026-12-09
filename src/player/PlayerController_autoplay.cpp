#include "PlayerController.h"

#include "ListeningStats.h"
#include "LocalLibrary.h"
#include "TrackRegistry.h"
#include "YtDlp.h"

#include <QDebug>

namespace moodify {
void PlayerController::maybeAutoplayNext()
{
    if (!hasTrack() || !autoplayEnabled()) {
        stopAtQueueEnd();
        return;
    }
    if (m_autoplayPending)
        return;

    startAutoplaySearch();
}

void PlayerController::maybeStartEarlyAutomix()
{
    // Automix: while the last queued track is still playing, search
    // ahead (past the halfway point) and extend the queue before it
    // ends, so the transition into the next song is seamless instead
    // of a gap while a search runs at queue end.
    if (!automixEnabled() || !m_playing || !hasTrack() || m_autoplayPending)
        return;
    if (m_repeat == RepeatOne || m_repeat == RepeatAll)
        return;
    if (m_playback.currentIndex() != m_playback.queue().size() - 1)
        return;
    if (m_currentTrack.durationSec < 60)
        return;
    const double fraction = double(m_positionMs) / (double(m_currentTrack.durationSec) * 1000.0);
    if (fraction < 0.5)
        return;
    const QString key = trackKey(m_currentTrack);
    if (key == m_automixSeedKey)
        return;
    m_automixSeedKey = key;
    m_autoplayEarly = true;
    startAutoplaySearch();
}

void PlayerController::startAutoplaySearch()
{
    m_autoplaySeed = m_currentTrack;

    const QString genre = m_autoplaySeed.genre.trimmed();
    const QString artist = m_autoplaySeed.artist.trimmed();

    QStringList queries;
    const auto addQuery = [&queries](const QString &query) {
        const QString cleaned = query.simplified();
        if (!cleaned.isEmpty() && !queries.contains(cleaned))
            queries.append(cleaned);
    };

    if (!genre.isEmpty()) {
        addQuery(QStringLiteral("%1 songs").arg(genre));
        if (!artist.isEmpty())
            addQuery(QStringLiteral("%1 %2 songs").arg(artist, genre));
    }
    if (!artist.isEmpty()) {
        addQuery(QStringLiteral("%1 top songs").arg(artist));
        addQuery(QStringLiteral("%1 songs").arg(artist));
    }
    if (queries.isEmpty())
        addQuery(QStringLiteral("%1 songs").arg(m_autoplaySeed.title));

    m_autoplayQueries = queries;
    m_autoplayQueryIndex = 0;
    m_autoplayPending = true;

    const QString basis = !genre.isEmpty() ? genre
                        : !artist.isEmpty() ? artist
                                            : m_autoplaySeed.title;
    qInfo() << "Autoplay: queue ended after" << m_autoplaySeed.title
            << "- searching for more" << basis << "songs";
    emit statusChanged(tr("Autoplay: finding more %1 songs…").arg(basis));
    m_autoplaySearcher->search(m_autoplayQueries.first(), 15);
}

void PlayerController::onAutoplaySearchFinished(const QVector<Track> &tracks)
{
    if (!m_autoplayPending || !hasTrack())
        return;



    if (trackKey(m_currentTrack) != trackKey(m_autoplaySeed)) {
        m_autoplayPending = false;
        m_autoplayEarly = false;
        return;
    }

    QSet<QString> queuedKeys;
    for (const Track &queued : m_playback.queue())
        queuedKeys.insert(trackKey(queued));
    const QSet<QString> recentKeys(m_recentKeys.begin(), m_recentKeys.end());

    // Taste feedback is respected by autoplay continuations, like radio.
    LocalLibrary *library = LocalLibrary::instance();
    const QSet<QString> hiddenKeys(library->tasteFeedbackKeys(TasteFeedbackKind::Hide).begin(),
                                   library->tasteFeedbackKeys(TasteFeedbackKind::Hide).end());
    const QSet<QString> dislikedKeys(
        library->tasteFeedbackKeys(TasteFeedbackKind::Dislike).begin(),
        library->tasteFeedbackKeys(TasteFeedbackKind::Dislike).end());
    const QSet<QString> bannedArtists(
        library->tasteFeedbackKeys(TasteFeedbackKind::BanArtist).begin(),
        library->tasteFeedbackKeys(TasteFeedbackKind::BanArtist).end());




    struct ScoredCandidate {
        Track track;
        int score = 0;
    };
    const auto norm = [](const QString &text) {
        return text.simplified().toLower();
    };
    const QString seedArtist = norm(m_autoplaySeed.artist);
    const QString seedGenre = norm(m_autoplaySeed.genre);

    QVector<ScoredCandidate> pool;
    int rank = 0;
    for (const Track &source : tracks) {
        ++rank;
        Track candidate = source;
        if (candidate.title.trimmed().isEmpty())
            continue;
        const QString key = trackKey(candidate);
        if (key == trackKey(m_autoplaySeed) || queuedKeys.contains(key)
            || recentKeys.contains(key) || hiddenKeys.contains(key)
            || dislikedKeys.contains(key)
            || bannedArtists.contains(candidate.artist.simplified().toLower()))
            continue;

        if (candidate.durationSec > 0
            && (candidate.durationSec < 60 || candidate.durationSec > 600))
            continue;
        ensureDisplayData(candidate);
        if (!m_autoplaySeed.genre.trimmed().isEmpty())
            candidate.genre = m_autoplaySeed.genre.trimmed();

        int score = qMax(0, 15 - rank);
        const QString candidateArtist = norm(candidate.artist);
        if (!seedArtist.isEmpty() && !candidateArtist.isEmpty()) {
            if (candidateArtist == seedArtist)
                score += 40;
            else if (candidateArtist.contains(seedArtist) || seedArtist.contains(candidateArtist))
                score += 25;
        }
        if (!seedGenre.isEmpty() && norm(candidate.genre) == seedGenre)
            score += 15;
        if (candidate.durationSec >= 150 && candidate.durationSec <= 300)
            score += 12;
        else if (candidate.durationSec >= 120 && candidate.durationSec <= 420)
            score += 6;
        if (candidate.explicitFlag == m_autoplaySeed.explicitFlag)
            score += 4;
        if (!candidate.album.isEmpty()
            && norm(candidate.album) == norm(m_autoplaySeed.album))
            score -= 15;
        pool.append({candidate, score});
    }

    // Listening-history bonus for the whole pool in two aggregate
    // queries (was two synchronous queries per candidate).
    if (m_stats && !pool.isEmpty()) {
        QVector<Track> poolTracks;
        poolTracks.reserve(pool.size());
        for (const ScoredCandidate &entry : pool)
            poolTracks.append(entry.track);
        const QVector<int> bonuses = m_stats->scoringBonuses(poolTracks);
        for (int i = 0; i < pool.size() && i < bonuses.size(); ++i)
            pool[i].score += bonuses.at(i);
    }

    QVector<Track> usable;
    QHash<QString, int> artistCounts;
    QString previousArtist = seedArtist;
    while (!pool.isEmpty() && usable.size() < 12) {
        int bestIndex = -1;
        int bestScore = -1000000;
        for (int i = 0; i < pool.size(); ++i) {
            int adjusted = pool.at(i).score;
            const QString artist = norm(pool.at(i).track.artist);
            if (!artist.isEmpty() && artist == previousArtist)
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
        const ScoredCandidate chosen = pool.takeAt(bestIndex);
        previousArtist = norm(chosen.track.artist);
        artistCounts[previousArtist] += 1;
        usable.append(chosen.track);
    }


    if (usable.size() >= 3 || m_autoplayQueryIndex + 1 >= m_autoplayQueries.size()) {
        finishAutoplay(usable);
        return;
    }

    ++m_autoplayQueryIndex;
    m_autoplaySearcher->search(m_autoplayQueries.at(m_autoplayQueryIndex), 15);
}

void PlayerController::onAutoplaySearchFailed(const QString &error)
{
    if (!m_autoplayPending)
        return;
    qWarning() << "Autoplay search failed:" << error.simplified();

    if (!hasTrack() || trackKey(m_currentTrack) != trackKey(m_autoplaySeed)) {
        m_autoplayPending = false;
        m_autoplayEarly = false;
        return;
    }

    if (m_autoplayQueryIndex + 1 < m_autoplayQueries.size()) {
        ++m_autoplayQueryIndex;
        m_autoplaySearcher->search(m_autoplayQueries.at(m_autoplayQueryIndex), 15);
        return;
    }

    m_autoplayPending = false;
    // An early Automix search that failed must not stop the track
    // that is still playing — the queue simply stays unextended.
    if (m_autoplayEarly && hasTrack() && trackKey(m_currentTrack) == trackKey(m_autoplaySeed)) {
        m_autoplayEarly = false;
        return;
    }
    m_autoplayEarly = false;
    stopAtQueueEnd();
}

void PlayerController::finishAutoplay(const QVector<Track> &tracks)
{
    m_autoplayPending = false;

    if (tracks.isEmpty() || !hasTrack()) {
        m_autoplayEarly = false;
        stopAtQueueEnd();
        return;
    }

    // Early Automix finish: the seed track is still playing, so only
    // extend the queue. Natural advance (EndOfMedia → next()) walks
    // into the appended tracks with the Automix crossfade.
    if (m_autoplayEarly && trackKey(m_currentTrack) == trackKey(m_autoplaySeed)) {
        m_autoplayEarly = false;
        m_playback.appendTracks(tracks);
        TrackRegistry::instance()->remember(tracks);
        emit queueChanged();
        qInfo() << "Automix: extended queue with" << tracks.size() << "similar songs";
        emit statusChanged(tr("Automix: queue extended with similar songs"));
        schedulePrefetch();
        return;
    }
    m_autoplayEarly = false;

    const int firstIndex = m_playback.appendTracks(tracks);
    TrackRegistry::instance()->remember(tracks);
    emit queueChanged();

    qInfo() << "Autoplay: continuing with" << tracks.first().title << "by"
            << tracks.first().artist << "(" << tracks.size() << "songs queued)";
    emit statusChanged(tr("Autoplay: playing similar songs"));

    m_playback.recordCurrentInNavigationHistory();
    m_playback.setCurrentIndex(firstIndex);
    if (m_shuffle)
        m_playback.rebuildShuffleBag();
    loadCurrent(true);
}

}
