#pragma once

#include "Track.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

// Pure logic behind the Search page "Artists" row. Search results mix
// catalog tracks (Spotify, Deezer, Jamendo: artist is real metadata)
// with YouTube tracks whose "artist" is the uploader channel, which is
// often a "<Name> - Topic" auto channel, a "<Name>VEVO" channel, or a
// lyric/label/aggregator channel that is not an artist at all.
namespace moodify {

struct SearchArtist {
    QString name;
    // Every contributing track, with artist rewritten to the cleaned
    // name when it differed, so opening the artist page (registry
    // lookup by exact name) finds them. The first entry is the card's
    // representative and prefers catalog tracks over YouTube ones.
    QVector<Track> tracks;
};

// Folds case, diacritics and punctuation so "Beyonce", "BEYONCÉ" and
// "Taylor Swift" / "TaylorSwift" compare equal.
inline QString artistDedupKey(const QString &name)
{
    const QString decomposed = name.normalized(QString::NormalizationForm_KD);
    QString key;
    key.reserve(decomposed.size());
    for (const QChar ch : decomposed) {
        if (ch.isLetterOrNumber())
            key.append(ch.toLower());
    }
    return key;
}

// Cleans a raw artist/channel string into a displayable artist name.
// Returns an empty string when the value is not an artist (label,
// lyric/karaoke/aggregator channel, title-like text). When
// `channelMarked` is given it is set to true if an auto-generated
// artist-channel marker ("- Topic", "VEVO", "Official ...") was
// stripped, which makes the remaining name trustworthy as an artist.
inline QString cleanArtistName(const QString &raw, bool *channelMarked = nullptr)
{
    if (channelMarked)
        *channelMarked = false;

    static thread_local const QRegularExpression topic(
        QStringLiteral(R"(\s*(?:-|–|—)?\s*topic$)"),
        QRegularExpression::CaseInsensitiveOption);
    static thread_local const QRegularExpression vevo(
        QStringLiteral(R"(\s*vevo$)"), QRegularExpression::CaseInsensitiveOption);
    static thread_local const QRegularExpression officialTail(
        QStringLiteral(R"(\s*(?:[-–—|]\s*)?official(?:\s+artist)?(?:\s+(?:channel|page|music|youtube(?:\s+channel)?))?$)"),
        QRegularExpression::CaseInsensitiveOption);
    static thread_local const QRegularExpression collab(
        QStringLiteral(R"(\s+(?:feat\.?|ft\.?|featuring)\s+.*$)"),
        QRegularExpression::CaseInsensitiveOption);

    QString name = raw.simplified();
    if (name.isEmpty())
        return {};

    bool marked = false;
    for (bool changed = true; changed;) {
        changed = false;
        for (const QRegularExpression *marker : {&topic, &vevo, &officialTail}) {
            const QRegularExpressionMatch match = marker->match(name);
            if (match.hasMatch() && match.capturedStart() > 0) {
                name.truncate(match.capturedStart());
                name = name.simplified();
                marked = true;
                changed = true;
            }
        }
    }

    name.remove(collab);
    // Several artists joined by ", " (Spotify) or ";": keep the primary
    // one. "Tyler, The Creator" is a single artist and is kept whole.
    for (int i = 0; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        if (ch == QLatin1Char(';')
            || (ch == QLatin1Char(',')
                && !name.mid(i + 1).trimmed().startsWith(QLatin1String("the "),
                                                          Qt::CaseInsensitive))) {
            name.truncate(i);
            break;
        }
    }
    name = name.simplified();

    if (name.size() < 2 || name.size() > 60)
        return {};
    if (name.contains(QStringLiteral(" - ")) || name.contains(QLatin1Char('|'))
        || name.contains(QLatin1Char('[')) || name.contains(QLatin1Char('('))
        || name.contains(QLatin1Char('@')) || name.contains(QStringLiteral("://")))
        return {};
    if (name.count(QLatin1Char(' ')) >= 6)
        return {};

    static thread_local const QRegularExpression notAnArtist(
        QStringLiteral(
            R"(\b(?:lyrics?|lyrical|karaoke|nightcore|playlists?|records|recordings|entertainment|music\s+group|music\s+publishing|publishing|channel|network|productions|various\s+artists|unknown\s+artist|youtube|tiktok|soundtracks?|covers?|remixes|hits)\b|\btv$|^(?:vevo|topic|official|music|songs?|audio|video|videos|mix|radio)$|^(?:sony|universal|warner|emi|bmg|atlantic|columbia|interscope|capitol|def\s+jam)\s+music\b|^(?:monstercat|nocopyrightsounds|ncs|trap\s+nation|mrsuicidesheep|proximity|vydia|the\s+orchard|t-?series|tips\s+(?:official|music)|saregama.*|zee\s+music.*|yrf|spinnin'?\s+records|ultra\s+music|believe|empire|cj\s+e&m.*|hybe\s+labels|smtown|jyp\s+entertainment)$)"),
        QRegularExpression::CaseInsensitiveOption);
    if (notAnArtist.match(name).hasMatch())
        return {};

    if (channelMarked)
        *channelMarked = marked;
    return name;
}

// Left side of an "Artist - Title" style video title, cleaned; empty
// when the title does not follow that shape.
inline QString artistFromTitle(const QString &title)
{
    static thread_local const QRegularExpression dashed(
        QStringLiteral(R"(^\s*(.+?)\s+(?:-|–|—)\s+\S)"));
    const QRegularExpressionMatch match = dashed.match(title);
    if (!match.hasMatch())
        return {};
    return cleanArtistName(match.captured(1));
}

// Builds the ordered, case-insensitively de-duplicated artist list.
//
// `catalogTracks` come from metadata sources (Spotify, Deezer, Jamendo)
// and their artist field is trusted. `youtubeTracks` carry an uploader
// channel in `artist`; a channel only becomes an artist when it is an
// auto artist channel ("X - Topic", "XVEVO", "X Official"), when its
// name matches a catalog artist, or when the video title is
// "<channel> - <song>" (self-titled artist channel). Everything else
// (lyric channels, labels, fan uploads) is dropped.
inline QVector<SearchArtist> deriveSearchArtists(const QVector<Track> &catalogTracks,
                                                 const QVector<Track> &youtubeTracks)
{
    QVector<SearchArtist> artists;
    QHash<QString, int> indexByKey;

    const auto add = [&](const QString &name, const Track &track) {
        const QString key = artistDedupKey(name);
        if (key.isEmpty())
            return;
        Track entry = track;
        entry.artist = name;
        const auto it = indexByKey.constFind(key);
        if (it == indexByKey.constEnd()) {
            indexByKey.insert(key, artists.size());
            artists.append(SearchArtist{name, {entry}});
            return;
        }
        artists[it.value()].tracks.append(entry);
    };

    QSet<QString> catalogKeys;
    for (const Track &track : catalogTracks) {
        const QString name = cleanArtistName(track.artist);
        if (name.isEmpty())
            continue;
        catalogKeys.insert(artistDedupKey(name));
        add(name, track);
    }

    for (const Track &track : youtubeTracks) {
        bool marked = false;
        const QString name = cleanArtistName(track.artist, &marked);
        const QString titleArtist = artistFromTitle(track.title);
        const QString titleKey = artistDedupKey(titleArtist);
        if (!name.isEmpty()) {
            const QString key = artistDedupKey(name);
            if (marked || key == titleKey || catalogKeys.contains(key)) {
                add(name, track);
                continue;
            }
        }
        if (catalogKeys.contains(titleKey))
            add(titleArtist, track);
    }
    return artists;
}

} // namespace moodify
