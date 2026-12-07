#pragma once

#include "Track.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>



class TrackRegistry
{
public:
    static TrackRegistry *instance();

    void remember(const QVector<Track> &tracks);
    QVector<Track> tracksByArtist(const QString &artist) const;
    QVector<Track> tracksByAlbum(const QString &album) const;

private:
    TrackRegistry() = default;

    static void appendUnique(QVector<Track> &tracks, QSet<QString> &keys, const Track &track);

    QHash<QString, QVector<Track>> m_byArtist;
    QHash<QString, QVector<Track>> m_byAlbum;
    QHash<QString, QSet<QString>> m_artistKeys;
    QHash<QString, QSet<QString>> m_albumKeys;
};
