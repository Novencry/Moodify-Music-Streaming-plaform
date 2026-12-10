#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QVector>

namespace moodify {

// One row of a "top tracks" chart computed from the plays table.
struct TopTrack {
    Track track;           // playCount holds `plays`
    int plays = 0;         // qualified plays in the window (see below)
    int listenedSec = 0;   // summed listened seconds in the window
    qint64 lastPlayed = 0; // epoch seconds of the most recent play
};

// One row of a "top artists" chart computed from the plays table.
struct TopArtist {
    QString name;
    int plays = 0;
    int listenedSec = 0;
};

// Persistent listening history (SQLite, moodify listening-stats.db).
// Every started track gets a plays row; finalizeCurrent() annotates it
// with how much was actually listened to. The top-tracks/artist
// charts count *qualified* plays — listened >= 30 s (or completed),
// matching the usual streaming definition — over a caller-supplied
// time window, so a profile page can show real "top tracks this
// month" instead of sample picks. Rows recorded before listened_sec
// existed fall back to completed/not-skipped.
class ListeningStats : public QObject
{
    Q_OBJECT
public:
    explicit ListeningStats(QObject *parent = nullptr);
    // Non-singleton construction against an explicit database file
    // (tests); owns a uniquely named connection, closed on destruction.
    explicit ListeningStats(const QString &databasePath, QObject *parent = nullptr);
    ~ListeningStats() override;

    // Closes and deregisters the connection. Called on aboutToQuit by
    // the owner (after the final play is finalized); the destructor
    // calls it too, but only while a QCoreApplication still exists.
    void closeDatabase();

    void recordStart(const Track &track);
    void finalizeCurrent(bool completedNaturally, double fractionPlayed);
    int scoringBonus(const Track &track) const;
    // Batched scoringBonus for many candidates: two aggregate queries
    // total instead of two per candidate. Result aligns with `tracks`.
    QVector<int> scoringBonuses(const QVector<Track> &tracks) const;

    // Qualified plays grouped by track, newest listening first.
    // `sinceSecs` is an epoch-seconds lower bound (0 = all time).
    QVector<TopTrack> topTracks(int limit, qint64 sinceSecs = 0) const;
    QVector<TopArtist> topArtists(int limit, qint64 sinceSecs = 0) const;
    int totalPlays(qint64 sinceSecs = 0) const;
    int totalListenedSec(qint64 sinceSecs = 0) const;

signals:
    // Emitted whenever a play is finalized (counts changed).
    void statsChanged();

private:
    bool ensureOpen() const;
    static QString databasePathFor(const QString &explicitPath);

    QString m_databasePath; // empty = default app-data location
    QString m_connectionName;
    mutable bool m_openAttempted = false;
    mutable bool m_disabled = false;
    qint64 m_currentRowId = -1;
    QString m_currentKey;
    int m_currentDurationSec = 0;
};

} // namespace moodify
