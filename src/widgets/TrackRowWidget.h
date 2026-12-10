#pragma once

#include "Track.h"

#include <QPixmap>
#include <QWidget>

class QEnterEvent;
class QContextMenuEvent;
class QVariantAnimation;
namespace moodify {
struct AppContext;
}



class TrackRowWidget : public QWidget
{
    Q_OBJECT
public:
    explicit TrackRowWidget(moodify::AppContext &context, QWidget *parent = nullptr);

    void setTrack(const Track &track, int number = -1, bool showCover = true,
                  bool showPlayCount = true);
    const Track &track() const { return m_track; }
    QSize sizeHint() const override { return QSize(420, 56); }
    QSize minimumSizeHint() const override { return QSize(220, 56); }

signals:
    void playRequested(const Track &track);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void animateHover(bool hovered);

    moodify::AppContext &m_context;
    Track m_track;
    QPixmap m_coverCache;
    int m_number = -1;
    bool m_showCover = true;
    bool m_showPlayCount = true;
    bool m_hover = false;
    qreal m_hoverProgress = 0.0;
    QVariantAnimation *m_hoverAnimation = nullptr;
};
