#pragma once

#include "Track.h"

#include <QFrame>
#include <QImage>
#include <QPixmap>
#include <QVideoFrame>

class CoverFadeOverlay;
class CoverWidget;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class TrackRowWidget;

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
    explicit NowPlayingPanel(QWidget *parent = nullptr);

    void showNowPlayingView();
    void showQueueView();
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
    Track nextTrack() const;


    bool handleQueueRemoveClick(const QPoint &position);

    QPushButton *m_nowPlayingButton = nullptr;
    QPushButton *m_queueButton = nullptr;
    QStackedWidget *m_stack = nullptr;

    CoverWidget *m_cover = nullptr;
    CoverFadeOverlay *m_coverFadeOverlay = nullptr;
    QString m_pendingArtworkKey;
    QPixmap m_placeholderCover;
    QLabel *m_title = nullptr;
    QLabel *m_artist = nullptr;
    QLabel *m_bio = nullptr;
    QLabel *m_credits = nullptr;
    TrackRowWidget *m_nextRow = nullptr;
    QLabel *m_nextHeader = nullptr;
    QLabel *m_videoTitle = nullptr;
    QWidget *m_videoContainer = nullptr;
    VideoSurfaceWidget *m_videoWidget = nullptr;

    QListWidget *m_queueList = nullptr;
    bool m_rebuildingQueue = false;
};
