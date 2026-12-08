#pragma once

#include "Track.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace moodify {

// JSON persistence for the local play history ("%APPDATA% …/play-history.json").
// Extracted from PlayerController so the wire format (de)serialization is
// unit testable without the player: parsePlayHistoryJson /
// serializePlayHistoryJson are pure QByteArray <-> QVector<Track>
// conversions, and the *File variants add atomic save / tolerant load.
//
// The on-disk format is a JSON array of track objects. Parsing skips
// entries with an empty title and caps the result at `maxItems` (the most
// recent plays are stored first). Serialization omits local file paths
// (resolved cache locations are a playback detail, not history) but keeps
// http(s) stream URLs: for sources like Jamendo the URL is the only way
// to play the track again.
QString defaultPlayHistoryPath();

QVector<Track> parsePlayHistoryJson(const QByteArray &json, int maxItems = 60);
QByteArray serializePlayHistoryJson(const QVector<Track> &history);

bool loadPlayHistoryFile(const QString &path, QVector<Track> &history, int maxItems = 60);
bool savePlayHistoryFile(const QString &path, const QVector<Track> &history);

} // namespace moodify
