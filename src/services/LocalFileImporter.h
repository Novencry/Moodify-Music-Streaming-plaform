#pragma once

#include "Track.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace moodify {

// Pure helpers for turning on-disk audio into Track objects and for
// .m3u playlist interchange. Kept free of widgets/settings so the
// parsing rules are unit-testable (tst_localimport).
namespace LocalFileImporter {

// Audio extensions recognized when scanning/importing local files.
bool isAudioFile(const QString &path);

// One local file -> playable Track. Artist/title come from an
// "Artist - Title" filename convention when present, else from the
// bare filename; duration is left 0 (the player reports it).
Track trackFromFile(const QString &path);

// Every audio file under folder (recursive, sorted by path).
QVector<Track> importFolder(const QString &folder);

// .m3u interchange. Export writes #EXTINF metadata + the file path
// (or the search query for non-local tracks). Import parses the same
// shape back; relative paths resolve against the playlist's folder.
QString exportPlaylist(const QVector<Track> &tracks, const QString &playlistName);
QVector<Track> parsePlaylist(const QString &contents, const QString &baseDir);

} // namespace LocalFileImporter
} // namespace moodify
