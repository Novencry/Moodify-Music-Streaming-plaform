#pragma once

#include "DeezerArtistClient.h"
#include "SampleData.h"
#include "Track.h"

#include <QVector>
#include <QWidget>

class CoverWidget;
class QGridLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;
namespace moodify {
struct AppContext;
class DeezerAlbumClient;
}



class ArtistPage : public QWidget
{
    Q_OBJECT
public:
    explicit ArtistPage(moodify::AppContext &context, const ArtistInfo &artist,
                        const QVector<Track> &extraTracks = {}, QWidget *parent = nullptr);

private:
    void rebuildPopular();
    void rebuildDiscography(int filter);
    void showRelated(const QVector<moodify::RelatedArtist> &artists);
    void playRelease(const moodify::ArtistRelease &release);
    void showBioDialog();

    moodify::AppContext &m_context;
    ArtistInfo m_artist;
    QVector<Track> m_artistTracks;
    // Deezer's releases for this artist; empty until loaded (or when the
    // artist is not on Deezer), when the discography falls back to the
    // albums of m_artistTracks.
    QVector<moodify::ArtistRelease> m_releases;
    int m_filter = 0;
    bool m_popularExpanded = false;
    QWidget *m_banner = nullptr;
    QVBoxLayout *m_popularRows = nullptr;
    QPushButton *m_seeMore = nullptr;
    QWidget *m_gridContainer = nullptr;
    QGridLayout *m_grid = nullptr;
    QWidget *m_relatedSection = nullptr;
    QGridLayout *m_relatedGrid = nullptr;
    QLabel *m_bio = nullptr;
    CoverWidget *m_aboutAvatar = nullptr;
    moodify::DeezerAlbumClient *m_releaseTracks = nullptr;
    QString m_releaseToPlay;
};
