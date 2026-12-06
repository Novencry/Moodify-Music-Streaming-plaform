#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace moodify {

struct SavedAlbum {
    QString title;
    QString artist;
};

struct SavedPlaylist {
    QString title;
    QString kind;
    QString id;
};

class SavedLibrary : public QObject
{
    Q_OBJECT
public:
    static SavedLibrary *instance();

    bool isAlbumSaved(const QString &title, const QString &artist) const;
    void setAlbumSaved(const QString &title, const QString &artist, bool saved);
    bool isArtistSaved(const QString &name) const;
    void setArtistSaved(const QString &name, bool saved);
    bool isPlaylistSaved(const QString &kind, const QString &id, const QString &title) const;
    void setPlaylistSaved(const QString &kind, const QString &id, const QString &title, bool saved);

    QVector<SavedAlbum> albums() const { return m_albums; }
    QStringList artists() const { return m_artists; }
    QVector<SavedPlaylist> playlists() const { return m_playlists; }

signals:
    void libraryChanged();

private:
    explicit SavedLibrary(QObject *parent = nullptr);
    void load();
    void save() const;

    QVector<SavedAlbum> m_albums;
    QStringList m_artists;
    QVector<SavedPlaylist> m_playlists;
};

} // namespace moodify
