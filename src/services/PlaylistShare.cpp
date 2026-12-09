#include "PlaylistShare.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace moodify {
namespace {

constexpr QLatin1String kLinkPrefix("moodify://playlist/");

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
    for (const QJsonValue &value : root.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject object = value.toObject();
        SharedPlaylistTrack track;
        track.source = object.value(QStringLiteral("s")).toString();
        track.id = object.value(QStringLiteral("id")).toString();
        track.title = object.value(QStringLiteral("t")).toString();
        track.artist = object.value(QStringLiteral("a")).toString();
        track.album = object.value(QStringLiteral("al")).toString();
        track.durationSec = object.value(QStringLiteral("d")).toInt();
        track.artworkUrl = object.value(QStringLiteral("art")).toString();
        if (!track.title.isEmpty())
            playlist.tracks.append(track);
    }
    *out = playlist;
    return true;
}

QString encodeShareLink(const SharedPlaylist &playlist)
{
    const QString payload = QString::fromUtf8(sharedPlaylistToJson(playlist));
    const QString encoded = payload.toUtf8()
                                .toBase64(QByteArray::Base64UrlEncoding
                                          | QByteArray::OmitTrailingEquals);
    return QString(kLinkPrefix) + encoded;
}

bool decodeShareLink(const QString &link, SharedPlaylist *out, QString *error)
{
    const QString trimmed = link.trimmed();
    if (!trimmed.startsWith(kLinkPrefix))
        return fail(error, QStringLiteral("not a Moodify playlist link"));
    const auto decoded = QByteArray::fromBase64Encoding(
        trimmed.mid(kLinkPrefix.size()).toLatin1(),
        QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok)
        return fail(error, QStringLiteral("corrupt playlist link"));
    return sharedPlaylistFromJson(decoded.decoded, out, error);
}

} // namespace moodify
