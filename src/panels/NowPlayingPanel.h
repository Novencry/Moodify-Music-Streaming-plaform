#pragma once

#include "Track.h"

#include <QFrame>
#include <QImage>
#include <QPixmap>
#include <QVideoFrame>

class ArtistAboutCard;
class CoverFadeOverlay;
class CoverWidget;
class CreditsCard;
class QLabel;
class QListWidget;
class QScrollArea;
class QStackedWidget;
class QToolButton;
class TrackRowWidget;
namespace moodify {
struct AppContext;
}

class VideoSurfaceWidget final : public QWidget
{
public:
    explicit VideoSurfaceWidget(QWidget *parent = nullptr);
    void setFrame(const QVideoFrame &frame);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QVideoFrame m_frame;
    QImage m_image;
    bool m_imageDirty = true;
};



class NowPlayingPanel : public QFrame
{
    Q_OBJECT
public:
    explicit NowPlayingPanel(moodify::AppContext &context, QWidget *parent = nullptr);

    void showNowPlayingView();
    void showQueueView();
    bool isQueueViewShown() const;
    VideoSurfaceWidget *videoSurface() const { return m_videoWidget; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void updateTrack(const Track &track);
    void updateQueue();
    void updateNextUp();
    void onQueueReordered(int movedRow);

private:
    void buildNowPlayingView();
    void buildQueueView();
    // Builds the (initially hidden) Queue page on first use; see ctor.
    void ensureQueueView();
    Track nextTrack() const;
    void fitCover();
    void updateLiked();


    bool handleQueueRemoveClick(const QPoint &position);

    moodify::AppContext &m_context;
    QStackedWidget *m_stack = nullptr;

    CoverWidget *m_cover = nullptr;
    CoverFadeOverlay *m_coverFadeOverlay = nullptr;
    QString m_pendingArtworkKey;
    QPixmap m_placeholderCover;
    QLabel *m_title = nullptr;
    QLabel *m_artist = nullptr;
    QToolButton *m_like = nullptr;
    QScrollArea *m_scroll = nullptr;
    ArtistAboutCard *m_about = nullptr;
    CreditsCard *m_credits = nullptr;
    QFrame *m_nextCard = nullptr;
    Track m_track;
    TrackRowWidget *m_nextRow = nullptr;
    QLabel *m_videoTitle = nullptr;
    QWidget *m_videoContainer = nullptr;
    VideoSurfaceWidget *m_videoWidget = nullptr;

    QListWidget *m_queueList = nullptr;
    bool m_queueViewBuilt = false;
    bool m_videoSinkConnected = false;
    bool m_rebuildingQueue = false;
};
