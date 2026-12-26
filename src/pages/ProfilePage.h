#pragma once

#include "Backend.h"

#include <QWidget>

class AvatarWidget;
class QLabel;
class QHBoxLayout;
class QBoxLayout;
class QShowEvent;
class QVBoxLayout;

namespace moodify {
struct AppContext;
struct LocalPlaylist;
}

// The signed-in/local profile page. Everything shown is real and
// persistent: the name/avatar/bio come from UserProfile, top tracks
// and artists are computed from ListeningStats over the last 30
// days, and the playlist row is the user's own library (local
// playlists + liked songs, plus Spotify playlists when connected).
// With no listening history yet the sections say so instead of
// showing sample content.
class ProfilePage : public QWidget
{
    Q_OBJECT
public:
    explicit ProfilePage(moodify::AppContext &context, QWidget *parent = nullptr);

    // Kept for the Spotify profileLoaded wiring: records the
    // account name on the persistent profile.
    void setAccountName(const QString &name);
    void setSpotifyPlaylists(const QVector<moodify::RemotePlaylist> &playlists);

    void refresh();

signals:
    void openWrappedRequested();

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void refreshHeader();
    void rebuildTopTracks();
    void rebuildTopArtists();
    void rebuildPlaylists();
    void editProfile();

    void arrange();

    moodify::AppContext &m_context;
    AvatarWidget *m_avatar = nullptr;
    QLabel *m_tagLabel = nullptr;
    QLabel *m_nameLabel = nullptr;
    QLabel *m_statsLabel = nullptr;
    QLabel *m_bioLabel = nullptr;
    QBoxLayout *m_headerButtons = nullptr;
    QVBoxLayout *m_topTracksLayout = nullptr;
    QWidget *m_topArtistsSection = nullptr;
    QHBoxLayout *m_topArtistsRow = nullptr;
    QHBoxLayout *m_playlistsRow = nullptr;
    QLabel *m_playlistsEmptyLabel = nullptr;
    QVector<moodify::RemotePlaylist> m_spotifyPlaylists;
};
