#include "PlayHistoryStore.h"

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

bool isStreamUrl(const QString &value)
{
    return value.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || value.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
}

} // namespace

QString defaultPlayHistoryPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/play-history.json");
}

QVector<Track> parsePlayHistoryJson(const QByteArray &json, int maxItems)
{
    QVector<Track> history;
    const QJsonArray items = QJsonDocument::fromJson(json).array();
    for (const QJsonValue &value : items) {
        const QJsonObject object = value.toObject();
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
        const QString stream = object.value(QStringLiteral("localFile")).toString();
        if (isStreamUrl(stream))
            track.localFile = stream;
        if (track.title.trimmed().isEmpty())
            continue;
        ensureDisplayData(track);
        history.append(track);
        if (history.size() >= maxItems)
            break;
    }
    return history;
}

QByteArray serializePlayHistoryJson(const QVector<Track> &history)
{
    QJsonArray items;
    for (const Track &track : history) {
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
        if (isStreamUrl(track.localFile))
            object.insert(QStringLiteral("localFile"), track.localFile);
        items.append(object);
    }
    return QJsonDocument(items).toJson();
}

bool loadPlayHistoryFile(const QString &path, QVector<Track> &history, int maxItems)
{
    history.clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    history = parsePlayHistoryJson(file.readAll(), maxItems);
    return true;
}

bool savePlayHistoryFile(const QString &path, const QVector<Track> &history)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    // QSaveFile writes to a temp file and atomically replaces the target
    // on commit, so a crash mid-write can't corrupt history.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(serializePlayHistoryJson(history));
    return file.commit();
}

} // namespace moodify
