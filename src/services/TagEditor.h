#pragma once

#include <QByteArray>
#include <QString>

namespace moodify {

struct AudioTags {
    QString title;
    QString artist;
    QString album;
    QByteArray coverImage; // embedded picture bytes (empty = none found)
    QString coverMime;
};

enum class TagFormat { Unsupported, Mp3, Flac };

// Metadata editing for imported local files. MP3 (ID3v2, read falls back
// to ID3v1) and FLAC (Vorbis comments + block pictures) are supported;
// writes are atomic (QSaveFile) and preserve every other frame/block
// and the audio payload byte-for-byte.
TagFormat tagFormatForFile(const QString &path);
bool readAudioTags(const QString &path, AudioTags *out, QString *error = nullptr);
// When replaceCover is false an empty coverImage leaves the embedded
// picture untouched; when true an empty coverImage removes it.
bool writeAudioTags(const QString &path, const AudioTags &tags, bool replaceCover = false,
                    QString *error = nullptr);

} // namespace moodify
