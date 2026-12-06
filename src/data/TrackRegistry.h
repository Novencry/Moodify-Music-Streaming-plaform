#pragma once

#include "Track.h"

#include <QHash>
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

    static void appendUnique(QVector<Track> &tracks, const Track &track);

    QHash<QString, QVector<Track>> m_byArtist;
    QHash<QString, QVector<Track>> m_byAlbum;
};
