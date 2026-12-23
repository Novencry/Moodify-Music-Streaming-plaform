#pragma once

#include <QString>
#include <QVector>

namespace moodify {

// A playlist or artist the user went to, for the tiles on Home.
struct RecentPlace {
    QString kind; // local | spotify | liked | spotify-liked | artist
    QString id;   // playlist id, or the artist's name
    QString title;
    QString coverKey;
    QString artworkUrl;
};

// The last visited playlists and artists, newest first, kept in QSettings.
class RecentPlaces
{
public:
    RecentPlaces();

    void record(const RecentPlace &place);
    const QVector<RecentPlace> &places() const { return m_places; }

private:
    QVector<RecentPlace> m_places;
};

} // namespace moodify
