#include "PlaybackSessionStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace moodify {
namespace {

constexpr int kMaxSessionTracks = 1000;

QJsonObject trackToJson(const Track &track)
{
    QJsonObject object;
    object.insert(QStringLiteral("source"), int(track.source));
    object.insert(QStringLiteral("id"), track.id);
    object.insert(QStringLiteral("title"), track.title);
    object.insert(QStringLiteral("artist"), track.artist);
    object.insert(QStringLiteral("album"), track.album);
    object.insert(QStringLiteral("albumId"), track.albumId);
    object.insert(QStringLiteral("year"), track.year);
    object.insert(QStringLiteral("genre"), track.genre);
    object.insert(QStringLiteral("durationSec"), track.durationSec);
    object.insert(QStringLiteral("artworkUrl"), track.artworkUrl);
    object.insert(QStringLiteral("coverKey"), track.coverKey);
    object.insert(QStringLiteral("explicit"), track.explicitFlag);
    object.insert(QStringLiteral("localFile"), track.localFile);
    return object;
}

Track trackFromJson(const QJsonObject &object)
{
    Track track;
    track.source = static_cast<TrackSource>(object.value(QStringLiteral("source")).toInt());
    track.id = object.value(QStringLiteral("id")).toString();
    track.title = object.value(QStringLiteral("title")).toString();
    track.artist = object.value(QStringLiteral("artist")).toString();
    track.album = object.value(QStringLiteral("album")).toString();
    track.albumId = object.value(QStringLiteral("albumId")).toString();
    track.year = object.value(QStringLiteral("year")).toInt();
    track.genre = object.value(QStringLiteral("genre")).toString();
    track.durationSec = object.value(QStringLiteral("durationSec")).toInt();
    track.artworkUrl = object.value(QStringLiteral("artworkUrl")).toString();
    track.coverKey = object.value(QStringLiteral("coverKey")).toString();
    track.explicitFlag = object.value(QStringLiteral("explicit")).toBool();
    track.localFile = object.value(QStringLiteral("localFile")).toString();
    return track;
}

} // namespace

QString defaultPlaybackSessionPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/playback-session.json");
}

QByteArray serializePlaybackSession(const PlaybackSession &session)
{
    QJsonArray items;
    for (const Track &track : session.queue)
        items.append(trackToJson(track));

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("currentIndex"), session.currentIndex);
    root.insert(QStringLiteral("positionMs"), session.positionMs);
    root.insert(QStringLiteral("queue"), items);
    return QJsonDocument(root).toJson();
}

bool parsePlaybackSession(const QByteArray &json, PlaybackSession &session)
{
    session = PlaybackSession{};
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.isEmpty())
        return false;

    int currentIndex = root.value(QStringLiteral("currentIndex")).toInt(-1);
    session.positionMs = qMax(0, root.value(QStringLiteral("positionMs")).toInt());

    const QJsonArray items = root.value(QStringLiteral("queue")).toArray();
    for (const QJsonValue &value : items) {
        Track track = trackFromJson(value.toObject());
        if (track.title.trimmed().isEmpty()) {
            if (session.queue.size() < currentIndex)
                --currentIndex;
            continue;
        }
        ensureDisplayData(track);
        session.queue.append(track);
        if (session.queue.size() >= kMaxSessionTracks)
            break;
    }
    session.currentIndex =
        currentIndex >= 0 && currentIndex < session.queue.size() ? currentIndex : -1;
    return !session.queue.isEmpty();
}

bool loadPlaybackSessionFile(const QString &path, PlaybackSession &session)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return parsePlaybackSession(file.readAll(), session);
}

bool savePlaybackSessionFile(const QString &path, const PlaybackSession &session)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(serializePlaybackSession(session));
    return file.commit();
}

} // namespace moodify
