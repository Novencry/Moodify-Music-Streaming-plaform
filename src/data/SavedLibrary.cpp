#include "SavedLibrary.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>

namespace moodify {

namespace {

QString savedLibraryFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/saved-library.json");
}

bool sameText(const QString &a, const QString &b)
{
    return a.simplified().compare(b.simplified(), Qt::CaseInsensitive) == 0;
}

bool samePlaylist(const SavedPlaylist &playlist, const QString &kind, const QString &id,
                  const QString &title)
{
    if (!sameText(playlist.kind, kind))
        return false;
    if (!id.isEmpty() && !playlist.id.isEmpty())
        return sameText(playlist.id, id);
    return sameText(playlist.title, title);
}

} // namespace

SavedLibrary *SavedLibrary::instance()
{
    static SavedLibrary *library = new SavedLibrary(QCoreApplication::instance());
    return library;
}

SavedLibrary::SavedLibrary(QObject *parent)
    : QObject(parent)
{
    load();
}

void SavedLibrary::load()
{
    m_albums.clear();
    m_artists.clear();
    m_playlists.clear();

    QFile file(savedLibraryFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        file.close();
        const QString backup = file.fileName() + QStringLiteral(".corrupt-")
            + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        qWarning() << "Saved library is unreadable, keeping a copy at" << backup;
        QFile::rename(file.fileName(), backup);
        return;
    }
    const QJsonObject root = document.object();

    for (const QJsonValue &value : root.value(QStringLiteral("albums")).toArray()) {
        const QJsonObject object = value.toObject();
        SavedAlbum album;
        album.title = object.value(QStringLiteral("title")).toString().trimmed();
        album.artist = object.value(QStringLiteral("artist")).toString().trimmed();
        if (!album.title.isEmpty())
            m_albums.append(album);
    }
    for (const QJsonValue &value : root.value(QStringLiteral("artists")).toArray()) {
        const QString name = value.toString().trimmed();
        if (!name.isEmpty())
            m_artists.append(name);
    }
    for (const QJsonValue &value : root.value(QStringLiteral("playlists")).toArray()) {
        const QJsonObject object = value.toObject();
        SavedPlaylist playlist;
        playlist.title = object.value(QStringLiteral("title")).toString().trimmed();
        playlist.kind = object.value(QStringLiteral("kind")).toString().trimmed();
        playlist.id = object.value(QStringLiteral("id")).toString().trimmed();
        if (!playlist.title.isEmpty() && !playlist.kind.isEmpty())
            m_playlists.append(playlist);
    }
}

void SavedLibrary::save() const
{
    QJsonArray albums;
    for (const SavedAlbum &album : std::as_const(m_albums)) {
        QJsonObject object;
        object.insert(QStringLiteral("title"), album.title);
        object.insert(QStringLiteral("artist"), album.artist);
        albums.append(object);
    }
    QJsonArray artists;
    for (const QString &name : std::as_const(m_artists))
        artists.append(name);
    QJsonArray playlists;
    for (const SavedPlaylist &playlist : std::as_const(m_playlists)) {
        QJsonObject object;
        object.insert(QStringLiteral("title"), playlist.title);
        object.insert(QStringLiteral("kind"), playlist.kind);
        object.insert(QStringLiteral("id"), playlist.id);
        playlists.append(object);
    }

    QJsonObject root;
    root.insert(QStringLiteral("albums"), albums);
    root.insert(QStringLiteral("artists"), artists);
    root.insert(QStringLiteral("playlists"), playlists);

    const QString path = savedLibraryFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson());
        file.commit();
    }
}

bool SavedLibrary::isAlbumSaved(const QString &title, const QString &artist) const
{
    for (const SavedAlbum &album : std::as_const(m_albums)) {
        if (sameText(album.title, title) && sameText(album.artist, artist))
            return true;
    }
    return false;
}

void SavedLibrary::setAlbumSaved(const QString &title, const QString &artist, bool saved)
{
    const QString cleanTitle = title.trimmed();
    const QString cleanArtist = artist.trimmed();
    if (cleanTitle.isEmpty())
        return;
    bool changed = false;
    for (int i = m_albums.size() - 1; i >= 0; --i) {
        if (sameText(m_albums.at(i).title, cleanTitle)
            && sameText(m_albums.at(i).artist, cleanArtist)) {
            if (!saved) {
                m_albums.removeAt(i);
                changed = true;
            }
        }
    }
    if (saved && !isAlbumSaved(cleanTitle, cleanArtist)) {
        m_albums.append({cleanTitle, cleanArtist});
        changed = true;
    }
    if (changed) {
        save();
        emit libraryChanged();
    }
}

bool SavedLibrary::isArtistSaved(const QString &name) const
{
    for (const QString &artist : std::as_const(m_artists)) {
        if (sameText(artist, name))
            return true;
    }
    return false;
}

void SavedLibrary::setArtistSaved(const QString &name, bool saved)
{
    const QString cleanName = name.trimmed();
    if (cleanName.isEmpty())
        return;
    bool changed = false;
    for (int i = m_artists.size() - 1; i >= 0; --i) {
        if (sameText(m_artists.at(i), cleanName)) {
            if (!saved) {
                m_artists.removeAt(i);
                changed = true;
            }
        }
    }
    if (saved && !isArtistSaved(cleanName)) {
        m_artists.append(cleanName);
        changed = true;
    }
    if (changed) {
        save();
        emit libraryChanged();
    }
}

bool SavedLibrary::isPlaylistSaved(const QString &kind, const QString &id,
                                   const QString &title) const
{
    for (const SavedPlaylist &playlist : std::as_const(m_playlists)) {
        if (samePlaylist(playlist, kind, id, title))
            return true;
    }
    return false;
}

void SavedLibrary::setPlaylistSaved(const QString &kind, const QString &id,
                                    const QString &title, bool saved)
{
    const QString cleanKind = kind.trimmed();
    const QString cleanId = id.trimmed();
    const QString cleanTitle = title.trimmed();
    if (cleanKind.isEmpty() || (cleanId.isEmpty() && cleanTitle.isEmpty()))
        return;
    bool changed = false;
    for (int i = m_playlists.size() - 1; i >= 0; --i) {
        const SavedPlaylist &playlist = m_playlists.at(i);
        if (samePlaylist(playlist, cleanKind, cleanId, cleanTitle)) {
            if (!saved) {
                m_playlists.removeAt(i);
                changed = true;
            }
        }
    }
    if (saved && !isPlaylistSaved(cleanKind, cleanId, cleanTitle)) {
        m_playlists.append({cleanTitle, cleanKind, cleanId});
        changed = true;
    }
    if (changed) {
        save();
        emit libraryChanged();
    }
}

} // namespace moodify
