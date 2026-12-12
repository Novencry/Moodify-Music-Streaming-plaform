#include "PlaylistShare.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace moodify {
namespace {

constexpr QLatin1String kLinkPrefix("moodify://playlist/");
constexpr int kMaxLinkChars = 256 * 1024;
constexpr quint32 kMaxDecodedBytes = 2 * 1024 * 1024;
constexpr int kMaxSharedTracks = 5000;

QString safeArtworkUrl(const QString &raw)
{
    const QUrl url(raw, QUrl::StrictMode);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != QLatin1String("https") && scheme != QLatin1String("http")))
        return {};
    return raw;
}

QJsonObject trackToJson(const SharedPlaylistTrack &track)
{
    QJsonObject object;
    object.insert(QStringLiteral("s"), track.source);
    object.insert(QStringLiteral("id"), track.id);
    object.insert(QStringLiteral("t"), track.title);
    object.insert(QStringLiteral("a"), track.artist);
    object.insert(QStringLiteral("al"), track.album);
    object.insert(QStringLiteral("d"), track.durationSec);
    object.insert(QStringLiteral("art"), track.artworkUrl);
    return object;
}

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

} // namespace

SharedPlaylistTrack sharedTrackFromTrack(const Track &track)
{
    SharedPlaylistTrack shared;
    shared.source = track.source == TrackSource::Spotify
        ? QStringLiteral("spotify")
        : QStringLiteral("youtube");
    shared.id = track.id;
    shared.title = track.title;
    shared.artist = track.artist;
    shared.album = track.album;
    shared.durationSec = track.durationSec;
    shared.artworkUrl = track.artworkUrl;
    return shared;
}

Track trackFromShared(const SharedPlaylistTrack &shared)
{
    Track track;
    track.source = shared.source == QLatin1String("spotify") ? TrackSource::Spotify
                                                             : TrackSource::YouTube;
    track.id = shared.id;
    track.title = shared.title;
    track.artist = shared.artist;
    track.album = shared.album;
    track.durationSec = shared.durationSec;
    track.artworkUrl = shared.artworkUrl;
    ensureDisplayData(track);
    return track;
}

SharedPlaylist sharedPlaylistFromTracks(const QString &title, const QVector<Track> &tracks)
{
    SharedPlaylist playlist;
    playlist.title = title;
    for (const Track &track : tracks)
        playlist.tracks.append(sharedTrackFromTrack(track));
    return playlist;
}

QByteArray sharedPlaylistToJson(const SharedPlaylist &playlist)
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("moodify-playlist"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("title"), playlist.title);
    QJsonArray tracks;
    for (const SharedPlaylistTrack &track : playlist.tracks)
        tracks.append(trackToJson(track));
    root.insert(QStringLiteral("tracks"), tracks);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool sharedPlaylistFromJson(const QByteArray &json, SharedPlaylist *out, QString *error)
{
    if (!out)
        return fail(error, QStringLiteral("internal error: null output"));
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isObject())
        return fail(error, QStringLiteral("not a playlist file"));
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("moodify-playlist"))
        return fail(error, QStringLiteral("not a Moodify playlist file"));
    if (root.value(QStringLiteral("version")).toInt() != 1)
        return fail(error, QStringLiteral("unsupported playlist version"));

    SharedPlaylist playlist;
    playlist.title = root.value(QStringLiteral("title")).toString();
    const QJsonArray trackArray = root.value(QStringLiteral("tracks")).toArray();
    if (trackArray.size() > kMaxSharedTracks)
        return fail(error, QStringLiteral("playlist has too many tracks"));
    for (const QJsonValue &value : trackArray) {
        const QJsonObject object = value.toObject();
        SharedPlaylistTrack track;
        track.source = object.value(QStringLiteral("s")).toString();
        track.id = object.value(QStringLiteral("id")).toString();
        track.title = object.value(QStringLiteral("t")).toString();
        track.artist = object.value(QStringLiteral("a")).toString();
        track.album = object.value(QStringLiteral("al")).toString();
        track.durationSec = object.value(QStringLiteral("d")).toInt();
        track.artworkUrl = safeArtworkUrl(object.value(QStringLiteral("art")).toString());
        if (!track.title.isEmpty())
            playlist.tracks.append(track);
    }
    *out = playlist;
    return true;
}

namespace {

// Compact v2 link payload: tuple arrays instead of per-track objects,
// no artwork URLs (re-resolved from title/artist on import), zlib
// compressed before base64url. Legacy v1 links (base64 of the full
// JSON file format) still decode via sharedPlaylistFromJson().
QByteArray sharedPlaylistToLinkJson(const SharedPlaylist &playlist)
{
    QJsonObject root;
    root.insert(QStringLiteral("v"), 2);
    root.insert(QStringLiteral("t"), playlist.title);
    QJsonArray tracks;
    for (const SharedPlaylistTrack &track : playlist.tracks) {
        tracks.append(QJsonArray{track.source, track.id, track.title, track.artist,
                                 track.album, track.durationSec});
    }
    root.insert(QStringLiteral("tr"), tracks);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool sharedPlaylistFromLinkJson(const QByteArray &json, SharedPlaylist *out, QString *error)
{
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isObject())
        return fail(error, QStringLiteral("not a playlist link"));
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("v")).toInt() != 2)
        return fail(error, QStringLiteral("unsupported playlist link version"));

    SharedPlaylist playlist;
    playlist.title = root.value(QStringLiteral("t")).toString();
    const QJsonArray trackArray = root.value(QStringLiteral("tr")).toArray();
    if (trackArray.size() > kMaxSharedTracks)
        return fail(error, QStringLiteral("playlist has too many tracks"));
    for (const QJsonValue &value : trackArray) {
        const QJsonArray fields = value.toArray();
        if (fields.size() < 4)
            continue;
        SharedPlaylistTrack track;
        track.source = fields.at(0).toString();
        track.id = fields.at(1).toString();
        track.title = fields.at(2).toString();
        track.artist = fields.at(3).toString();
        if (fields.size() > 4)
            track.album = fields.at(4).toString();
        if (fields.size() > 5)
            track.durationSec = fields.at(5).toInt();
        if (!track.title.isEmpty())
            playlist.tracks.append(track);
    }
    *out = playlist;
    return true;
}

} // namespace

QString encodeShareLink(const SharedPlaylist &playlist)
{
    const QByteArray compressed = qCompress(sharedPlaylistToLinkJson(playlist), 9);
    const QString encoded = compressed.toBase64(QByteArray::Base64UrlEncoding
                                                | QByteArray::OmitTrailingEquals);
    return QString(kLinkPrefix) + encoded;
}

bool decodeShareLink(const QString &link, SharedPlaylist *out, QString *error)
{
    const QString trimmed = link.trimmed();
    if (trimmed.size() > kMaxLinkChars)
        return fail(error, QStringLiteral("playlist link is too large"));
    if (!trimmed.startsWith(kLinkPrefix))
        return fail(error, QStringLiteral("not a Moodify playlist link"));
    const auto decoded = QByteArray::fromBase64Encoding(
        trimmed.mid(kLinkPrefix.size()).toLatin1(),
        QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok)
        return fail(error, QStringLiteral("corrupt playlist link"));

    QByteArray json;
    if (decoded.decoded.startsWith('{')) {
        json = decoded.decoded; // legacy v1: uncompressed JSON payload
    } else {
        if (decoded.decoded.size() < 4)
            return fail(error, QStringLiteral("corrupt playlist link"));
        const quint32 declaredSize = (quint32(quint8(decoded.decoded.at(0))) << 24)
            | (quint32(quint8(decoded.decoded.at(1))) << 16)
            | (quint32(quint8(decoded.decoded.at(2))) << 8)
            | quint32(quint8(decoded.decoded.at(3)));
        if (declaredSize > kMaxDecodedBytes)
            return fail(error, QStringLiteral("playlist link is too large"));
        json = qUncompress(decoded.decoded);
        if (json.isEmpty())
            return fail(error, QStringLiteral("corrupt playlist link"));
    }
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (document.isObject() && document.object().contains(QStringLiteral("tr")))
        return sharedPlaylistFromLinkJson(json, out, error);
    return sharedPlaylistFromJson(json, out, error);
}

} // namespace moodify
