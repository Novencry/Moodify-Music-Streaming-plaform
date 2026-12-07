#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QVector>

namespace moodify {

class ListeningStats : public QObject
{
    Q_OBJECT
public:
    explicit ListeningStats(QObject *parent = nullptr);

    void recordStart(const Track &track);
    void finalizeCurrent(bool completedNaturally, double fractionPlayed);
    int scoringBonus(const Track &track) const;
    // Batched scoringBonus for many candidates: two aggregate queries
    // total instead of two per candidate. Result aligns with `tracks`.
    QVector<int> scoringBonuses(const QVector<Track> &tracks) const;

private:
    bool ensureOpen() const;

    QString m_connectionName;
    mutable bool m_openAttempted = false;
    mutable bool m_disabled = false;
    qint64 m_currentRowId = -1;
    QString m_currentKey;
    int m_currentDurationSec = 0;
};

} // namespace moodify
