#pragma once

#include <QColor>
#include <QHash>
#include <QMetaType>
#include <QRegularExpression>
#include <QString>

enum class TrackSource { YouTube, Spotify };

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

enum class TrackVariant { Original, MusicVideo, LyricVideo, Live, Cover, Remix, Acoustic, Other };

inline TrackVariant trackVariantOf(const Track &track)
{
    const QString title = track.title.toLower();
    if (title.contains(QStringLiteral("official music video"))
        || title.contains(QStringLiteral("music video"))
        || title.contains(QStringLiteral("official video"))
        || title.contains(QStringLiteral("(mv)")) || title.contains(QStringLiteral("[mv]"))
        || title.contains(QStringLiteral("music vid")))
        return TrackVariant::MusicVideo;
    if (title.contains(QStringLiteral("lyric video")) || title.contains(QStringLiteral("lyrics video"))
        || title.contains(QStringLiteral("official lyric")))
        return TrackVariant::LyricVideo;

    static const QRegularExpression liveWord(QStringLiteral(R"(\blive\b)"));
    const auto liveMatch = liveWord.match(title);
    if (liveMatch.hasMatch() && liveMatch.capturedStart() > 0)
        return TrackVariant::Live;

    static const QRegularExpression remixWord(QStringLiteral(R"(\bremix\b)"));
    if (remixWord.match(title).hasMatch())
        return TrackVariant::Remix;

    static const QRegularExpression coverWord(QStringLiteral(R"(\bcover\b)"));
    if (coverWord.match(title).hasMatch())
        return TrackVariant::Cover;

    static const QRegularExpression acousticWord(QStringLiteral(R"(\bacoustic\b)"));
    if (acousticWord.match(title).hasMatch())
        return TrackVariant::Acoustic;

    static const QRegularExpression otherWord(
        QStringLiteral(R"(\b(karaoke|instrumental|nightcore|sped\s*up|slowed(?:\s*\+\s*reverb)?|reverb|lo-?fi|8d)\b)"));
    if (otherWord.match(title).hasMatch())
        return TrackVariant::Other;

    return TrackVariant::Original;
}

inline QString trackVariantBadge(const Track &track)
{
    switch (trackVariantOf(track)) {
    case TrackVariant::MusicVideo:
        return QStringLiteral("Music Video");
    case TrackVariant::LyricVideo:
        return QStringLiteral("Lyric Video");
    case TrackVariant::Live:
        return QStringLiteral("Live");
    case TrackVariant::Cover:
        return QStringLiteral("Cover");
    case TrackVariant::Remix:
        return QStringLiteral("Remix");
    case TrackVariant::Acoustic:
        return QStringLiteral("Acoustic");
    case TrackVariant::Other: {
        static const QRegularExpression keyword(
            QStringLiteral(R"(\b(karaoke|instrumental|nightcore|sped\s*up|slowed(?:\s*\+\s*reverb)?|reverb|lo-?fi|8d)\b)"),
            QRegularExpression::CaseInsensitiveOption);
        const auto match = keyword.match(track.title);
        return match.hasMatch() ? match.captured(1).trimmed() : QString();
    }
    case TrackVariant::Original:
        return QString();
    }
    return QString();
}

inline QString trackVariantLabel(const Track &track)
{
    return trackVariantBadge(track);
}

inline QString originalTrackTitle(const Track &track)
{
    QString title = track.title;

    static const QRegularExpression bracketed(QStringLiteral(R"([\[(][^\]\)]*[\]\)])"));
    static const QRegularExpression noiseWord(
        QStringLiteral(R"(\b(official|music\s*video|lyric|video|audio|visualizer|live|cover|remix|acoustic|karaoke|instrumental|hd|hq|4k|explicit|remaster|performance|nightcore|sped|slowed|reverb|lo-?fi|8d|mv|topic)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    QString cleaned;
    int last = 0;
    QRegularExpressionMatchIterator it = bracketed.globalMatch(title);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (!noiseWord.match(match.captured()).hasMatch())
            continue;
        cleaned += title.mid(last, match.capturedStart() - last);
        last = match.capturedEnd();
    }
    cleaned += title.mid(last);
    title = cleaned;

    static const QRegularExpression officialTail(QStringLiteral(R"(\s*-\s*official\b.*$)"),
                                                  QRegularExpression::CaseInsensitiveOption);
    title.remove(officialTail);
    static const QRegularExpression coverByTail(QStringLiteral(R"(\s+cover\s+by\s+.*$)"),
                                                 QRegularExpression::CaseInsensitiveOption);
    title.remove(coverByTail);
    const int pipe = title.indexOf(QStringLiteral(" | "));
    if (pipe > 0)
        title = title.left(pipe);
    return title.simplified();
}

inline bool isOfficialLabelTrack(const Track &track)
{
    static const QStringList labels = {
        QStringLiteral("polyeast records"), QStringLiteral("sony music"),
        QStringLiteral("universal music"), QStringLiteral("star music"),
        QStringLiteral("mca music"), QStringLiteral("ivory music"),
        QStringLiteral("warner music"), QStringLiteral("himig ng kabataan"),
    };
    const QString artist = track.artist.simplified().toLower();
    if (artist.endsWith(QStringLiteral("- topic")) || artist.endsWith(QStringLiteral(" topic")))
        return true;
    if (artist.contains(QStringLiteral("vevo")))
        return true;
    for (const QString &label : labels) {
        if (artist.contains(label))
            return true;
    }
    return false;
}

// Fills the display-only fields (cover gradient) for tracks that came from a
// backend, so every page can render artwork without special cases.
inline void ensureDisplayData(Track &track)
{
    if (track.coverKey.isEmpty())
        track.coverKey = track.album.isEmpty() ? track.title : track.album;
    if (!track.color1.isValid() || !track.color2.isValid()) {
        const uint seed = uint(qHash(track.coverKey));
        track.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        track.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
    }
}
