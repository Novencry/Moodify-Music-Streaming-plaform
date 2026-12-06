#include "SampleData.h"

namespace {

Track makeTrack(const AlbumInfo &album, const ArtistInfo &artist, const QString &title,
                int duration, bool explicitFlag, int index)
{
    Track track;
    track.title = title;
    track.artist = artist.name;
    track.album = album.title;
    track.durationSec = duration;
    track.explicitFlag = explicitFlag;
    track.coverKey = album.title;
    track.color1 = album.color1;
    track.color2 = album.color2;
    track.dateAdded = QStringLiteral("%1 %2, 202%3")
                          .arg(index % 2 ? QStringLiteral("Nov") : QStringLiteral("Oct"))
                          .arg(3 + index % 9)
                          .arg(2 + index % 4);
    track.playCount = 1200000 + index * 345678;
    return track;
}

QStringList poeticLines()
{
    return {
        QStringLiteral("Streetlights blur into a river of gold"),
        QStringLiteral("I keep your voice inside my coat"),
        QStringLiteral("Every window hums a different song"),
        QStringLiteral("And somehow I still know the words"),
        QStringLiteral("We were dancing in the static"),
        QStringLiteral("Barefoot on the radio"),
        QStringLiteral("If tomorrow comes too early"),
        QStringLiteral("I will meet you where the colors go"),
        QStringLiteral("Midnight opens like a door"),
        QStringLiteral("All the quiet rushes in"),
        QStringLiteral("Hold the moment, let it breathe"),
        QStringLiteral("We are exactly where we've been"),
        QStringLiteral("Chasing echoes through the city"),
        QStringLiteral("Every heartbeat keeps the time"),
        QStringLiteral("I don't need to know the ending"),
        QStringLiteral("I just need you in the rhyme"),
        QStringLiteral("The morning finds us upside down"),
        QStringLiteral("Laughing at the skyline glow"),
        QStringLiteral("What a beautiful collision"),
        QStringLiteral("What a lovely way to go"),
    };
}

}

SampleData &SampleData::instance()
{
    static SampleData data;
    return data;
}

SampleData::SampleData()
{
    m_artists = {
        {0, QStringLiteral("Nova Lane"),
         QStringLiteral("Nova Lane is a neon-pop songwriter from Lisbon who built a following "
                        "uploading bedroom demos before her debut album Neon Tide turned her into "
                        "a global headliner. Her music pairs shimmering synths with disarmingly "
                        "direct diary entries about love, distance and city lights."),
         14280512, QColor("#7B4DFF"), QColor("#FF5DA2"), true},
        {1, QStringLiteral("Echo Harbor"),
         QStringLiteral("Echo Harbor is an indie-rock quartet from Portland. Formed in a shared "
                        "warehouse, the band trades in warm guitar loops, motorik drums and songs "
                        "that feel like long drives home. Glass Gardens is their most intimate "
                        "record yet."),
         4321098, QColor("#0E7490"), QColor("#22D3EE"), true},
        {2, QStringLiteral("Mira Sol"),
         QStringLiteral("Mira Sol makes velvet-smooth R&B about sunlight, memory and the space "
                        "between people. Raised between Bogotá and Miami, she writes in both "
                        "English and Spanish and produces most of her own records."),
         8721544, QColor("#B45309"), QColor("#FBBF24"), false},
        {3, QStringLiteral("The Static Bloom"),
         QStringLiteral("The Static Bloom is the solo project of multi-instrumentalist Wren "
                        "Castillo. Fuzz pedals, broken tape machines and surrealist lyrics collide "
                        "in songs that sound like a garden growing through a speaker."),
         2114300, QColor("#15803D"), QColor("#86EFAC"), true},
        {4, QStringLiteral("Kite & Ember"),
         QStringLiteral("Folk duo Kite & Ember met at a campfire jam in the Appalachians. Their "
                        "harmonies are close enough to feel whispered, and their songs wander "
                        "between meadow and porch light."),
         1543870, QColor("#9D174D"), QColor("#FB7185"), false},
        {5, QStringLiteral("Lumen Field"),
         QStringLiteral("Lumen Field is an electronic producer who turns field recordings into "
                        "widescreen club music. Afterglow was assembled from sounds captured on "
                        "night trains across Europe."),
         6630912, QColor("#1E3A8A"), QColor("#60A5FA"), true},
        {6, QStringLiteral("Sable Youth"),
         QStringLiteral("Sable Youth writes dense, cinematic rap about growing up in the city. "
                        "Concrete Poetry is part memoir, part love letter to the subway system "
                        "that raised him."),
         5098761, QColor("#4C1D95"), QColor("#A78BFA"), true},
        {7, QStringLiteral("Orion Park"),
         QStringLiteral("Orion Park is the ambient-pop alias of producer Jun Park. Slow Orbit "
                        "was recorded mostly at night, using a broken piano, a cassette deck and "
                        "an unreasonable number of soft synths."),
         3278450, QColor("#065F46"), QColor("#34D399"), true},
    };

    auto addAlbum = [this](const QString &artistName, const QString &title, int year,
                           const QColor &c1, const QColor &c2,
                           const QVector<QPair<QString, QPair<int, bool>>> &songs) {
        const ArtistInfo *artist = artistByName(artistName);
        if (!artist)
            return;
        AlbumInfo album;
        album.id = m_albums.size();
        album.title = title;
        album.artist = artistName;
        album.year = year;
        album.color1 = c1;
        album.color2 = c2;
        int index = m_tracks.size();
        for (const auto &song : songs) {
            Track track = makeTrack(album, *artist, song.first, song.second.first,
                                    song.second.second, index++);
            album.tracks.append(track);
            m_tracks.append(track);
        }
        m_albums.append(album);
    };

    addAlbum(QStringLiteral("Nova Lane"), QStringLiteral("Neon Tide"), 2025,
             QColor("#7B4DFF"), QColor("#FF5DA2"),
             {{QStringLiteral("Neon Tide"), {214, false}},
              {QStringLiteral("Satellite Heart"), {198, false}},
              {QStringLiteral("Electric Blue"), {231, false}}});
    addAlbum(QStringLiteral("Nova Lane"), QStringLiteral("Midnight Polaroid"), 2023,
             QColor("#312E81"), QColor("#F472B6"),
             {{QStringLiteral("Midnight Polaroid"), {226, false}},
              {QStringLiteral("Camera Flash"), {187, true}},
              {QStringLiteral("Polaroid Ghost"), {245, false}}});
    addAlbum(QStringLiteral("Echo Harbor"), QStringLiteral("Glass Gardens"), 2024,
             QColor("#0E7490"), QColor("#22D3EE"),
             {{QStringLiteral("Glass Gardens"), {252, false}},
              {QStringLiteral("Greenhouse"), {221, false}},
              {QStringLiteral("Reflections"), {198, false}}});
    addAlbum(QStringLiteral("Mira Sol"), QStringLiteral("Golden Hour"), 2025,
             QColor("#B45309"), QColor("#FBBF24"),
             {{QStringLiteral("Golden Hour"), {209, false}},
              {QStringLiteral("Honeyglass"), {236, false}},
              {QStringLiteral("Amber"), {194, false}}});
    addAlbum(QStringLiteral("The Static Bloom"), QStringLiteral("Paper Satellites"), 2022,
             QColor("#15803D"), QColor("#86EFAC"),
             {{QStringLiteral("Paper Satellites"), {238, true}},
              {QStringLiteral("Folded Sky"), {205, false}},
              {QStringLiteral("Static Bloom"), {219, false}}});
    addAlbum(QStringLiteral("Kite & Ember"), QStringLiteral("Wildflower Radio"), 2024,
             QColor("#9D174D"), QColor("#FB7185"),
             {{QStringLiteral("Wildflower Radio"), {241, false}},
              {QStringLiteral("Dandelion"), {203, false}},
              {QStringLiteral("Meadowlark"), {227, false}}});
    addAlbum(QStringLiteral("Lumen Field"), QStringLiteral("Afterglow"), 2025,
             QColor("#1E3A8A"), QColor("#60A5FA"),
             {{QStringLiteral("Afterglow"), {256, false}},
              {QStringLiteral("Lumen"), {223, false}},
              {QStringLiteral("Night Drive"), {247, false}}});
    addAlbum(QStringLiteral("Sable Youth"), QStringLiteral("Concrete Poetry"), 2023,
             QColor("#4C1D95"), QColor("#A78BFA"),
             {{QStringLiteral("Concrete Poetry"), {196, true}},
              {QStringLiteral("Subway Verse"), {181, true}},
              {QStringLiteral("City Haiku"), {207, false}}});
    addAlbum(QStringLiteral("Orion Park"), QStringLiteral("Slow Orbit"), 2024,
             QColor("#065F46"), QColor("#34D399"),
             {{QStringLiteral("Slow Orbit"), {264, false}},
              {QStringLiteral("Tidal"), {229, false}},
              {QStringLiteral("Quiet Comet"), {241, false}}});

    auto addPlaylist = [this](const QString &title, const QString &description,
                              const QString &creator, const QColor &c1, const QColor &c2,
                              const QVector<int> &trackIndexes) {
        PlaylistInfo playlist;
        playlist.id = m_playlists.size();
        playlist.title = title;
        playlist.description = description;
        playlist.creator = creator;
        playlist.color1 = c1;
        playlist.color2 = c2;
        playlist.isPublic = true;
        for (int index : trackIndexes) {
            if (index >= 0 && index < m_tracks.size())
                playlist.tracks.append(m_tracks[index]);
        }
        m_playlists.append(playlist);
    };

    addPlaylist(QStringLiteral("Today's Top Hits"),
                QStringLiteral("The biggest songs right now, updated every day."),
                QStringLiteral("Spotify"), QColor("#E13300"), QColor("#FF8A00"),
                {0, 6, 9, 12, 15, 3, 18, 21, 24, 5});
    addPlaylist(QStringLiteral("Chill Vibes"),
                QStringLiteral("Soft edges, slow tempos and nowhere to be."),
                QStringLiteral("Spotify"), QColor("#1E3A8A"), QColor("#38BDF8"),
                {24, 25, 26, 9, 10, 13, 16, 19});
    addPlaylist(QStringLiteral("Late Night Drive"),
                QStringLiteral("Neon on the dashboard, city sliding past."),
                QStringLiteral("Alex Morgan"), QColor("#4C1D95"), QColor("#F472B6"),
                {1, 4, 7, 15, 18, 22, 12, 6});
    addPlaylist(QStringLiteral("Focus Flow"),
                QStringLiteral("Instrumental-leaning cuts for deep work."),
                QStringLiteral("Spotify"), QColor("#065F46"), QColor("#34D399"),
                {24, 26, 14, 17, 20, 8, 11});
    addPlaylist(QStringLiteral("Sunset Sessions"),
                QStringLiteral("Warm guitars and golden-hour harmonies."),
                QStringLiteral("Alex Morgan"), QColor("#B45309"), QColor("#FBBF24"),
                {9, 10, 11, 15, 16, 17, 3});
    addPlaylist(QStringLiteral("Indie Discoveries"),
                QStringLiteral("Fresh finds from the edges of the map."),
                QStringLiteral("Spotify"), QColor("#0E7490"), QColor("#22D3EE"),
                {6, 7, 8, 12, 13, 14, 20, 21});
    addPlaylist(QStringLiteral("Bass Drop"),
                QStringLiteral("Low end therapy. Turn it up."),
                QStringLiteral("Alex Morgan"), QColor("#7C2D12"), QColor("#F97316"),
                {21, 22, 23, 18, 19, 0, 5});
    addPlaylist(QStringLiteral("Acoustic Mornings"),
                QStringLiteral("Coffee, sunlight and six strings."),
                QStringLiteral("Spotify"), QColor("#3F3F46"), QColor("#A1A1AA"),
                {15, 16, 17, 9, 11, 25});
}

const ArtistInfo *SampleData::artistByName(const QString &name) const
{
    for (const ArtistInfo &artist : m_artists) {
        if (artist.name.compare(name, Qt::CaseInsensitive) == 0)
            return &artist;
    }
    return nullptr;
}

const ArtistInfo *SampleData::artistById(int id) const
{
    for (const ArtistInfo &artist : m_artists) {
        if (artist.id == id)
            return &artist;
    }
    return nullptr;
}

const AlbumInfo *SampleData::albumByTitle(const QString &title) const
{
    for (const AlbumInfo &album : m_albums) {
        if (album.title.compare(title, Qt::CaseInsensitive) == 0)
            return &album;
    }
    return nullptr;
}

const AlbumInfo *SampleData::albumById(int id) const
{
    for (const AlbumInfo &album : m_albums) {
        if (album.id == id)
            return &album;
    }
    return nullptr;
}

const PlaylistInfo *SampleData::playlistById(int id) const
{
    for (const PlaylistInfo &playlist : m_playlists) {
        if (playlist.id == id)
            return &playlist;
    }
    return nullptr;
}

QVector<AlbumInfo> SampleData::albumsByArtist(const QString &artist) const
{
    QVector<AlbumInfo> result;
    for (const AlbumInfo &album : m_albums) {
        if (album.artist.compare(artist, Qt::CaseInsensitive) == 0)
            result.append(album);
    }
    return result;
}

QVector<Track> SampleData::likedSongs() const
{
    QVector<Track> result;
    const QVector<int> liked = {0, 3, 6, 9, 12, 15, 18, 21, 24};
    for (int index : liked) {
        if (index < m_tracks.size())
            result.append(m_tracks[index]);
    }
    return result;
}

QStringList SampleData::lyricLines(const Track &track) const
{
    QStringList lines = poeticLines();
    lines.prepend(track.title + QStringLiteral(" (") + track.artist + QStringLiteral(")"));
    lines.append(QStringLiteral("..."));
    return lines;
}
