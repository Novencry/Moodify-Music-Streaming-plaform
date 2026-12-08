#pragma once

#include "SampleData.h"
#include "Track.h"

#include <QVector>
#include <QWidget>

#include <functional>

class QPushButton;
class TrackTableView;



class PlaylistPage : public QWidget
{
    Q_OBJECT
public:
    explicit PlaylistPage(const PlaylistInfo &playlist, QWidget *parent = nullptr);
    explicit PlaylistPage(const AlbumInfo &album, QWidget *parent = nullptr);



    void setTracks(const QVector<Track> &tracks);
    // Marks this page as backed by a LocalLibrary playlist (id >= 0):
    // track menus gain "Remove from playlist" and the header title
    // becomes inline-renameable.
    void setLocalPlaylistId(int playlistId);
    int trackCount() const { return m_tracks.size(); }
    void setLibraryKey(const QString &kind, const QString &id, const QString &title,
                       const QString &artist = {});

private:
    void setup(const QString &badge, const QString &title, const QString &description,
               const std::function<QString(int, const QString &)> &metaFormatter,
               const QColor &color1, const QColor &color2,
               const QString &coverKey, const QVector<Track> &tracks,
               const QString &coverUrl = {});

    void refreshSaveButton();
    void toggleLibrarySave();
    bool isSavedToLibrary() const;
    // Real open.spotify.com link for this page, or empty when it has none.
    QString shareLink() const;

    TrackTableView *m_table = nullptr;
    QWidget *m_header = nullptr;
    QPushButton *m_saveButton = nullptr;
    QString m_libraryKind;
    QString m_libraryId;
    QString m_libraryTitle;
    QString m_libraryArtist;
    std::function<QString(int, const QString &)> m_metaFormatter;
    QVector<Track> m_tracks;
    int m_localPlaylistId = -1;
};
