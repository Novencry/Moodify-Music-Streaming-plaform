#pragma once

#include "SampleData.h"
#include "Track.h"

#include <QVector>
#include <QWidget>

class CoverWidget;
class QGridLayout;
namespace moodify {
struct AppContext;
}



class ArtistPage : public QWidget
{
    Q_OBJECT
public:
    explicit ArtistPage(moodify::AppContext &context, const ArtistInfo &artist,
                        const QVector<Track> &extraTracks = {}, QWidget *parent = nullptr);

private:
    void rebuildDiscography(int filter);
    void showBioDialog();

    moodify::AppContext &m_context;
    ArtistInfo m_artist;
    QVector<Track> m_artistTracks;
    QWidget *m_gridContainer = nullptr;
    QGridLayout *m_grid = nullptr;
    CoverWidget *m_aboutAvatar = nullptr;
};
