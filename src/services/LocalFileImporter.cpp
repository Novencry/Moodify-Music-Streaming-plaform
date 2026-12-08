#include "LocalFileImporter.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTextStream>
#include <QUrl>

namespace moodify {
namespace LocalFileImporter {
namespace {

const QStringList kAudioExtensions = {
    QStringLiteral("mp3"),  QStringLiteral("flac"), QStringLiteral("wav"),
    QStringLiteral("ogg"),  QStringLiteral("m4a"),  QStringLiteral("aac"),
    QStringLiteral("opus"), QStringLiteral("wma"),  QStringLiteral("aif"),
    QStringLiteral("aiff"), QStringLiteral("webm"),
};

// "01. Artist - Title" / "Artist - Title" / "Title" filename parsing.
// A leading track number ("01. ", "01 - ") is not part of the title.
void splitFileName(const QString &fileName, QString &artist, QString &title)
{
    static const QRegularExpression trackNumber(
        QStringLiteral(R"(^0*\d{1,3}\s*[-._]\s+)"));
    QString base = fileName;
    base.remove(trackNumber);

    const int sep = base.indexOf(QStringLiteral(" - "));
    if (sep > 0) {
        artist = base.left(sep).trimmed();
        title = base.mid(sep + 3).trimmed();
    } else {
        artist.clear();
        title = base.trimmed();
    }
    if (title.isEmpty())
        title = fileName.trimmed();
}

} // namespace

bool isAudioFile(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return kAudioExtensions.contains(ext);
}

Track trackFromFile(const QString &path)
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = QUrl::fromLocalFile(path).toString();
    track.localFile = path;
    const QFileInfo info(path);
    splitFileName(info.completeBaseName(), track.artist, track.title);
    if (track.artist.isEmpty())
        track.artist = QStringLiteral("Unknown Artist");
    ensureDisplayData(track);
    return track;
}

QVector<Track> importFolder(const QString &folder)
{
    QVector<Track> tracks;
    if (folder.trimmed().isEmpty() || !QFileInfo(folder).isDir())
        return tracks;

    QStringList files;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (isAudioFile(path))
            files.append(path);
    }
    files.sort(Qt::CaseInsensitive);
    tracks.reserve(files.size());
    for (const QString &path : files)
        tracks.append(trackFromFile(path));
    return tracks;
}

QString exportPlaylist(const QVector<Track> &tracks, const QString &playlistName)
{
    QString out = QStringLiteral("#EXTM3U\n#PLAYLIST:%1\n").arg(playlistName);
    for (const Track &track : tracks) {
        const int duration = track.durationSec > 0 ? track.durationSec : -1;
        out += QStringLiteral("#EXTINF:%1,%2 - %3\n").arg(duration).arg(track.artist, track.title);
        out += track.localFile.isEmpty() ? track.searchQuery() : track.localFile;
        out += QLatin1Char('\n');
    }
    return out;
}

QVector<Track> parsePlaylist(const QString &contents, const QString &baseDir)
{
    QVector<Track> tracks;
    QString pendingArtist;
    QString pendingTitle;
    int pendingDuration = 0;

    QTextStream stream(const_cast<QString *>(&contents));
    QString line;
    while (stream.readLineInto(&line)) {
        line = line.trimmed();
        if (line.isEmpty())
            continue;
        if (line.startsWith(QLatin1Char('#'))) {
            if (line.startsWith(QStringLiteral("#EXTINF:"), Qt::CaseInsensitive)) {
                const QString body = line.mid(8);
                const int comma = body.indexOf(QLatin1Char(','));
                if (comma >= 0) {
                    bool ok = false;
                    pendingDuration = body.left(comma).trimmed().toInt(&ok);
                    if (!ok)
                        pendingDuration = 0;
                    const QString label = body.mid(comma + 1).trimmed();
                    const int sep = label.indexOf(QStringLiteral(" - "));
                    if (sep > 0) {
                        pendingArtist = label.left(sep).trimmed();
                        pendingTitle = label.mid(sep + 3).trimmed();
                    } else {
                        pendingArtist.clear();
                        pendingTitle = label;
                    }
                }
            }
            continue;
        }

        Track track;
        track.source = TrackSource::YouTube;
        track.durationSec = pendingDuration;
        QString target = line;
        if (target.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive))
            target = QUrl(target).toLocalFile();

        const bool looksLikePath = target.contains(QLatin1Char('/'))
                                   || target.contains(QLatin1Char('\\'))
                                   || isAudioFile(target);
        if (looksLikePath) {
            QString path = target;
            if (!QFileInfo(path).isAbsolute())
                path = QDir(baseDir).absoluteFilePath(path);
            track.localFile = path;
            track.id = QUrl::fromLocalFile(path).toString();
            if (!pendingTitle.isEmpty()) {
                track.artist = pendingArtist;
                track.title = pendingTitle;
            } else {
                splitFileName(QFileInfo(path).completeBaseName(), track.artist, track.title);
            }
        } else {
            // Not a path: a bare "Artist - Title" search query.
            track.id = target;
            track.artist = pendingArtist;
            track.title = pendingTitle;
            if (track.title.isEmpty()) {
                const int sep = target.indexOf(QStringLiteral(" - "));
                if (sep > 0) {
                    track.artist = target.left(sep).trimmed();
                    track.title = target.mid(sep + 3).trimmed();
                } else {
                    track.title = target;
                }
            }
        }
        if (track.artist.isEmpty())
            track.artist = QStringLiteral("Unknown Artist");
        if (!track.title.isEmpty()) {
            ensureDisplayData(track);
            tracks.append(track);
        }
        pendingArtist.clear();
        pendingTitle.clear();
        pendingDuration = 0;
    }
    return tracks;
}

} // namespace LocalFileImporter
} // namespace moodify
