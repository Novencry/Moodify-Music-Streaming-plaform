#pragma once

#include "Track.h"

#include <QPixmap>
#include <QWidget>

class CoverWidget;
class ElideLabel;
class VideoSurfaceWidget;
class QLabel;
class QPushButton;
class QToolButton;
class QParallelAnimationGroup;

namespace moodify {

struct AppContext;

// Floating mini-player: a compact pill that stays on top while the
// main window is minimized/behind other apps. Same transport as the
// PlayerBar plus a restore action back to the full window. Drag by
// the background; double-click also restores.
class MiniPlayer : public QWidget
{
    Q_OBJECT
public:
    explicit MiniPlayer(AppContext &context, QWidget *parent = nullptr);

    void showAnimated();
    bool isMiniVisible() const { return isVisible(); }

signals:
    void restoreRequested();
    // Emitted when the pill's own close button hides it, so the
    // owner can sync its toggle button state.
    void miniClosed();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void updateTrack(const Track &track);
    void updatePlayback(bool playing);
    void refreshGlassBg();
    QToolButton *makeButton(const QString &icon, const QString &tooltip, int size = 18);
    void placeDefault();
    void setVideoActive(bool active);

    AppContext &m_context;
    CoverWidget *m_cover = nullptr;
    VideoSurfaceWidget *m_videoSurface = nullptr;
    bool m_sinkConnected = false;
    ElideLabel *m_title = nullptr;
    ElideLabel *m_artist = nullptr;
    QPushButton *m_playPause = nullptr;
    bool m_playing = false;
    QParallelAnimationGroup *m_openAnim = nullptr;
    bool m_hasPlaced = false;
    Track m_track;
    // Blurred artwork (48px bucket upscaled) painted under the glass
    // tint in paintEvent, regenerated per track/window height.
    QPixmap m_glassBg;
};

} // namespace moodify
