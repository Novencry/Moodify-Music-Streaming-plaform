#pragma once

#include "SampleData.h"
#include "Track.h"

#include <QVector>
#include <QWidget>

#include <functional>

class QLabel;
class QPushButton;
class TrackTableView;
namespace moodify {
struct AppContext;
}



class PlaylistPage : public QWidget
{
    Q_OBJECT
public:
    explicit PlaylistPage(moodify::AppContext &context, const PlaylistInfo &playlist,
                    QWidget *parent = nullptr);
    explicit PlaylistPage(moodify::AppContext &context, const AlbumInfo &album,
                    QWidget *parent = nullptr);



    void setTracks(const QVector<Track> &tracks);
    // Marks this page as backed by a LocalLibrary playlist (id >= 0):
    // track menus gain "Remove from playlist" and the header title
    // becomes inline-renameable.
    void setLocalPlaylistId(int playlistId);
    int trackCount() const { return m_tracks.size(); }
    void setLibraryKey(const QString &kind, const QString &id, const QString &title,
                       const QString &artist = {});
    // Virtual pages (Downloaded, smart mixes) have no library entry to
    // save; hide the Save button for them.
    void hideSaveButton();
    // Shown in place of the song list while it is empty.
    void setEmptyText(const QString &text);

private:
    void setup(const QString &badge, const QString &title, const QString &description,
               const std::function<QString(int, const QString &)> &metaFormatter,
               const QColor &color1, const QColor &color2,
               const QString &coverKey, const QVector<Track> &tracks,
               const QString &coverUrl = {});

    void refreshSaveButton();
    void toggleLibrarySave();
    void refreshDownloadButton();
    void refreshRadioButton();
    void changeEvent(QEvent *event) override;
    void toggleDownloads();
    // Drops hidden tracks and banned artists (taste feedback) from lists.
    QVector<Track> filteredTracks(const QVector<Track> &tracks) const;
    bool isSavedToLibrary() const;
    // Real open.spotify.com link for this page, or empty when it has none.
    QString shareLink() const;

    moodify::AppContext &m_context;
    TrackTableView *m_table = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QWidget *m_header = nullptr;
    QPushButton *m_saveButton = nullptr;
    QPushButton *m_downloadButton = nullptr;
    QPushButton *m_radioButton = nullptr;
    QString m_libraryKind;
    QString m_libraryId;
    QString m_libraryTitle;
    QString m_libraryArtist;
    std::function<QString(int, const QString &)> m_metaFormatter;
    QVector<Track> m_tracks;
    int m_localPlaylistId = -1;
};
