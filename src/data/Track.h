#pragma once

#include <QColor>
#include <QHash>
#include <QMetaType>
#include <QString>
#include <QVector>

enum class TrackSource { YouTube, Spotify };
enum class TrackVariant { Original, MusicVideo, LyricVideo, Live, Cover, Remix, Acoustic, Other };

struct Track {
    TrackSource source = TrackSource::YouTube;
    QString id;
    QString title;
    QString artist;
    QString album;
    QString albumId;
    int year = 0;
    QString genre;
    int durationSec = 0;
    QString artworkUrl;
    QString canvasUrl;
    QString localFile;

    QString coverKey;
    QColor color1;
    QColor color2;
    bool explicitFlag = false;
    // Cached title-variant classification (see trackVariantOf in
    // Track.cpp), filled by ensureDisplayData() at ingest so paint code
    // never re-runs regexes over the title.
    TrackVariant variant = TrackVariant::Original;
    QString variantBadge;
    bool variantComputed = false;
    QString dateAdded;
    qint64 playCount = 0;

    QString searchQuery() const {
        if (artist.isEmpty())
            return title;
        return artist + QStringLiteral(" - ") + title;
    }
};

Q_DECLARE_METATYPE(Track)

inline QString trackKey(const Track &track)
{
    return track.artist + QLatin1Char('|') + track.title;
}

inline QString formatDuration(int seconds)
{
    if (seconds < 0)
        seconds = 0;
    return QStringLiteral("%1:%2")
        .arg(seconds / 60)
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

inline bool operator==(const Track &a, const Track &b)
{
    return a.artist == b.artist && a.title == b.title;
}

inline bool operator!=(const Track &a, const Track &b)
{
    return !(a == b);
}

// Title-variant classification (regex-based; implementations in
// Track.cpp). Returns the cached classification when ensureDisplayData()
// has run, otherwise computes it on the fly.
TrackVariant trackVariantOf(const Track &track);
QString trackVariantBadge(const Track &track);
QString trackVariantLabel(const Track &track);
QString originalTrackTitle(const Track &track);
bool isOfficialLabelTrack(const Track &track);

struct ArtistCredit {
    QString name;
    bool featured = false;
};
// The artists a song names, in its artist field ("Dave, Tems") and as
// "(feat. ...)" in its title, each once.
QVector<ArtistCredit> creditedArtists(const Track &track);

// Fills the display-only fields (cover gradient, cached variant) for
// tracks that came from a backend, so every page can render artwork
// without special cases.
void ensureDisplayData(Track &track);

// Separates the album (or title) from the artist in a cover key, so two
// albums that share a name do not share artwork. Text after it is not
// shown on placeholder covers.
inline constexpr QChar kCoverKeyArtistSeparator{0x1F};
QString defaultCoverKey(const Track &track);
