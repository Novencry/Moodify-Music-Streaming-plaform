#include "TrackTableView.h"

#include "TrackDelegate.h"
#include "TrackTableModel.h"

#include <QContextMenuEvent>
#include <QHeaderView>
#include <QMouseEvent>
#include <QScrollBar>

TrackTableView::TrackTableView(QWidget *parent)
    : QTableView(parent)
{
    m_model = new TrackTableModel(this);
    setModel(m_model);
    setItemDelegate(new TrackDelegate(this));

    setShowGrid(false);
    setFrameShape(QFrame::NoFrame);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setAlternatingRowColors(false);
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setWordWrap(false);
    setTextElideMode(Qt::ElideRight);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(56);

    QHeaderView *header = horizontalHeader();
    header->setHighlightSections(false);
    header->setFixedHeight(34);
    header->setSectionResizeMode(TrackTableModel::IndexColumn, QHeaderView::Fixed);
    header->setSectionResizeMode(TrackTableModel::TitleColumn, QHeaderView::Stretch);
    header->setSectionResizeMode(TrackTableModel::AlbumColumn, QHeaderView::Fixed);
    header->setSectionResizeMode(TrackTableModel::DateColumn, QHeaderView::Fixed);
    header->setSectionResizeMode(TrackTableModel::DurationColumn, QHeaderView::Fixed);



    setColumnWidth(TrackTableModel::IndexColumn, 44);
    setColumnWidth(TrackTableModel::AlbumColumn, 180);
    setColumnWidth(TrackTableModel::DateColumn, 130);
    setColumnWidth(TrackTableModel::DurationColumn, 130);
}

void TrackTableView::setTracks(const QVector<Track> &tracks)
{
    m_model->setTracks(tracks);
    m_hoveredRow = -1;
}

void TrackTableView::setCompact(bool compact)
{
    m_compact = compact;
    verticalHeader()->setDefaultSectionSize(compact ? 48 : 56);
    updateColumnVisibility();
    viewport()->update();
}

void TrackTableView::updateColumnVisibility()
{
    const int width = viewport()->width();
    const bool hideAlbum = m_compact || width < 560;
    const bool hideDate = m_compact || width < 720;
    if (isColumnHidden(TrackTableModel::AlbumColumn) != hideAlbum)
        setColumnHidden(TrackTableModel::AlbumColumn, hideAlbum);
    if (isColumnHidden(TrackTableModel::DateColumn) != hideDate)
        setColumnHidden(TrackTableModel::DateColumn, hideDate);
}

void TrackTableView::resizeEvent(QResizeEvent *event)
{
    QTableView::resizeEvent(event);
    updateColumnVisibility();
}

void TrackTableView::mouseMoveEvent(QMouseEvent *event)
{
    const QModelIndex index = indexAt(event->pos());
    const int row = index.isValid() ? index.row() : -1;
    if (row != m_hoveredRow) {
        m_hoveredRow = row;
        viewport()->update();
    }

    if (row >= 0) {
        const QRect cell = visualRect(m_model->index(row, TrackTableModel::DurationColumn));
        const bool actionable = TrackDelegate::heartRect(cell).contains(event->pos())
            || TrackDelegate::menuRect(cell).contains(event->pos());
        viewport()->setCursor(actionable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    } else {
        viewport()->setCursor(Qt::ArrowCursor);
    }
    QTableView::mouseMoveEvent(event);
}

void TrackTableView::leaveEvent(QEvent *event)
{
    if (m_hoveredRow != -1) {
        m_hoveredRow = -1;
        viewport()->update();
    }
    QTableView::leaveEvent(event);
}

void TrackTableView::mousePressEvent(QMouseEvent *event)
{
    const QModelIndex index = indexAt(event->pos());
    if (event->button() == Qt::LeftButton && index.isValid()) {
        const int row = index.row();
        const QRect cell = visualRect(m_model->index(row, TrackTableModel::DurationColumn));
        if (TrackDelegate::heartRect(cell).contains(event->pos())) {
            emit likeRequested(m_model->trackAt(row));
            return;
        }
        if (TrackDelegate::menuRect(cell).contains(event->pos())) {
            emit menuRequested(m_model->trackAt(row), viewport()->mapToGlobal(event->pos()));
            return;
        }
        if (index.column() == TrackTableModel::IndexColumn) {
            emit trackActivated(m_model->trackAt(row));
            return;
        }
    }
    QTableView::mousePressEvent(event);
}

void TrackTableView::mouseDoubleClickEvent(QMouseEvent *event)
{
    const QModelIndex index = indexAt(event->pos());
    if (index.isValid()) {
        emit trackActivated(m_model->trackAt(index.row()));
        return;
    }
    QTableView::mouseDoubleClickEvent(event);
}

void TrackTableView::contextMenuEvent(QContextMenuEvent *event)
{
    const QModelIndex index = indexAt(event->pos());
    if (index.isValid()) {
        emit menuRequested(m_model->trackAt(index.row()), event->globalPos());
        return;
    }
    QTableView::contextMenuEvent(event);
}
