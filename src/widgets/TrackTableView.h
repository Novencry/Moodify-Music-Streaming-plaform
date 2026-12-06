#pragma once

#include "Track.h"

#include <QTableView>
#include <QVector>

class TrackTableModel;

class TrackTableView : public QTableView
{
    Q_OBJECT
public:
    explicit TrackTableView(QWidget *parent = nullptr);

    void setTracks(const QVector<Track> &tracks);
    TrackTableModel *trackModel() const { return m_model; }
    int hoveredRow() const { return m_hoveredRow; }
    void setCompact(bool compact);

signals:
    void trackActivated(const Track &track);
    void likeRequested(const Track &track);
    void menuRequested(const Track &track, const QPoint &globalPosition);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:


    void updateColumnVisibility();

    TrackTableModel *m_model = nullptr;
    int m_hoveredRow = -1;
    bool m_compact = false;
};
