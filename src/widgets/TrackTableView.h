#pragma once

#include "Track.h"

#include <QTableView>
#include <QVector>

class TrackTableModel;
namespace moodify {
struct AppContext;
}

class TrackTableView : public QTableView
{
    Q_OBJECT
public:
    explicit TrackTableView(moodify::AppContext &context, QWidget *parent = nullptr);

    void setTracks(const QVector<Track> &tracks);
    TrackTableModel *trackModel() const { return m_model; }
    int hoveredRow() const { return m_hoveredRow; }
    void setCompact(bool compact);
    // True while the keyboard drives the list (Tab in, arrows): the
    // delegate then draws the focus ring on the current row.
    bool keyboardFocused() const { return m_keyboardFocus && hasFocus(); }

signals:
    void trackActivated(const Track &track, int row);
    void likeRequested(const Track &track);
    void menuRequested(const Track &track, const QPoint &globalPosition, int row);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:


    void updateColumnVisibility();

    moodify::AppContext &m_context;
    TrackTableModel *m_model = nullptr;
    int m_hoveredRow = -1;
    bool m_compact = false;
    bool m_keyboardFocus = false;
};
