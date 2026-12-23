#include "TrackTableView.h"
#include "AppContext.h"

#include "Theme.h"
#include "TrackDelegate.h"
#include "TrackTableModel.h"

#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>

namespace {

// Header that paints its labels on the same grid as the rows: "#" stays
// centered over the row numbers, text columns start at the row text
// inset, and Duration right-aligns to the exact inset where duration
// values end (the delegate reserves the last 70px of the cell for the
// hover heart/menu icons). The stock header aligned Duration over the
// full column, so the label and its values never lined up.
class TrackHeaderView : public QHeaderView
{
public:
    explicit TrackHeaderView(QWidget *parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent)
    {
        // The viewport auto-fills with the dark palette color; disable
        // it so the card shows through behind the labels.
        viewport()->setAutoFillBackground(false);
    }

protected:
    // Skip QHeaderView's palette background fill: sections are painted
    // directly onto the card, making the header seamless with it.
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event);
        // QHeaderView paints into its viewport, not onto itself.
        QPainter painter(viewport());
        for (int logicalIndex = 0; logicalIndex < count(); ++logicalIndex) {
            if (isSectionHidden(logicalIndex))
                continue;
            const QRect rect(sectionViewportPosition(logicalIndex), 0,
                             sectionSize(logicalIndex), height());
            paintSection(&painter, rect, logicalIndex);
        }
    }

    // Painted directly (instead of via CE_HeaderSection) so the label
    // grid above is exact and the header stays seamless with the card;
    // label color/font match the QHeaderView::section rule in
    // Theme::styleSheet().
    void paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const override
    {
        painter->save();

        // Seamless: no filled band or top border; the labels sit
        // directly on the card like the rows below (paintEvent below
        // skips the widget's palette background fill entirely), with
        // only a faint hairline underneath.
        painter->setPen(Theme::darkMode() ? QColor(255, 255, 255, 35) : QColor(0, 0, 0, 28));
        painter->drawLine(rect.bottomLeft() - QPoint(0, 1), rect.bottomRight() - QPoint(0, 1));

        const QString text = model() ? model()
                                         ->headerData(logicalIndex, Qt::Horizontal,
                                                      Qt::DisplayRole)
                                         .toString()
                                     : QString();
        if (!text.isEmpty()) {
            const bool duration = logicalIndex == TrackTableModel::DurationColumn;
            const QRect textRect =
                duration ? rect.adjusted(10, 0, -70, 0) : rect.adjusted(10, 0, -10, 0);
            const Qt::Alignment alignment =
                duration ? (Qt::AlignRight | Qt::AlignVCenter)
                         : logicalIndex == TrackTableModel::IndexColumn
                               ? Qt::AlignCenter
                               : (Qt::AlignLeft | Qt::AlignVCenter);

            // Matches the QHeaderView::section font in Theme::styleSheet().
            QFont labelFont = font();
            labelFont.setPixelSize(12);
            labelFont.setWeight(QFont::DemiBold);
            painter->setFont(labelFont);
            painter->setPen(Theme::darkMode() ? QColor(255, 255, 255, 215)
                                              : QColor(0x34, 0x34, 0x3C));
            painter->drawText(textRect, alignment,
                              painter->fontMetrics().elidedText(text, Qt::ElideRight,
                                                                textRect.width()));
        }

        painter->restore();
    }
};

} // namespace

TrackTableView::TrackTableView(moodify::AppContext &context, QWidget *parent)
    : QTableView(parent)
    , m_context(context)
{
    m_model = new TrackTableModel(this);
    setModel(m_model);
    setItemDelegate(new TrackDelegate(m_context, this));

    setShowGrid(false);
    setFrameShape(QFrame::NoFrame);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setAlternatingRowColors(false);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    // The table is one Tab stop: arrows move between rows, Tab leaves it.
    setTabKeyNavigation(false);
    setWordWrap(false);
    setTextElideMode(Qt::ElideRight);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(Theme::scaled(56));

    setHorizontalHeader(new TrackHeaderView(this));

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
    setColumnWidth(TrackTableModel::DurationColumn, 150); // 70px icon gutter + room for "Duration"
}

void TrackTableView::setTracks(const QVector<Track> &tracks)
{
    m_model->setTracks(tracks);
    m_hoveredRow = -1;
    updateColumnVisibility();
}

void TrackTableView::setCompact(bool compact)
{
    m_compact = compact;
    verticalHeader()->setDefaultSectionSize(Theme::scaled(compact ? 48 : 56));
    updateColumnVisibility();
    viewport()->update();
}

void TrackTableView::updateColumnVisibility()
{
    const int width = viewport()->width();
    const bool hideAlbum = m_compact || width < 560 || !m_model->hasAlbums();
    const bool hideDate = m_compact || width < 720 || !m_model->hasDatesAdded();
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

void TrackTableView::focusInEvent(QFocusEvent *event)
{
    m_keyboardFocus = Theme::isKeyboardFocusReason(event->reason());
    QTableView::focusInEvent(event);
    if (m_keyboardFocus && !currentIndex().isValid() && m_model->rowCount() > 0)
        selectionModel()->setCurrentIndex(m_model->index(0, TrackTableModel::TitleColumn),
                                          QItemSelectionModel::NoUpdate);
    viewport()->update();
}

void TrackTableView::focusOutEvent(QFocusEvent *event)
{
    m_keyboardFocus = false;
    QTableView::focusOutEvent(event);
    viewport()->update();
}

void TrackTableView::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space) {
        const QModelIndex current = currentIndex();
        if (current.isValid() && !event->isAutoRepeat())
            emit trackActivated(m_model->trackAt(current.row()), current.row());
        return;
    }
    m_keyboardFocus = true;
    QTableView::keyPressEvent(event);
    viewport()->update();
}

void TrackTableView::mouseMoveEvent(QMouseEvent *event)
{
    const QModelIndex index = indexAt(event->pos());
    const int row = index.isValid() ? index.row() : -1;
    if (row != m_hoveredRow) {
        const int oldRow = m_hoveredRow;
        m_hoveredRow = row;
        // Repaint only the two affected rows, not the whole viewport
        // (mouse sweeps across the list used to repaint every row).
        const auto updateRow = [this](int r) {
            if (r < 0 || !m_model)
                return;
            const QRect cell = visualRect(m_model->index(r, 0));
            viewport()->update(QRect(0, cell.y(), viewport()->width(), cell.height()));
        };
        updateRow(oldRow);
        updateRow(row);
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
        const int oldRow = m_hoveredRow;
        m_hoveredRow = -1;
        if (m_model) {
            const QRect cell = visualRect(m_model->index(oldRow, 0));
            viewport()->update(QRect(0, cell.y(), viewport()->width(), cell.height()));
        }
    }
    QTableView::leaveEvent(event);
}

void TrackTableView::mousePressEvent(QMouseEvent *event)
{
    m_keyboardFocus = false;
    const QModelIndex index = indexAt(event->pos());
    if (event->button() == Qt::LeftButton && index.isValid()) {
        const int row = index.row();
        const QRect cell = visualRect(m_model->index(row, TrackTableModel::DurationColumn));
        if (TrackDelegate::heartRect(cell).contains(event->pos())) {
            emit likeRequested(m_model->trackAt(row));
            return;
        }
        if (TrackDelegate::menuRect(cell).contains(event->pos())) {
            emit menuRequested(m_model->trackAt(row), viewport()->mapToGlobal(event->pos()), row);
            return;
        }
        if (index.column() == TrackTableModel::IndexColumn) {
            emit trackActivated(m_model->trackAt(row), row);
            return;
        }
    }
    QTableView::mousePressEvent(event);
}

void TrackTableView::mouseDoubleClickEvent(QMouseEvent *event)
{
    const QModelIndex index = indexAt(event->pos());
    if (index.isValid()) {
        emit trackActivated(m_model->trackAt(index.row()), index.row());
        return;
    }
    QTableView::mouseDoubleClickEvent(event);
}

void TrackTableView::contextMenuEvent(QContextMenuEvent *event)
{
    if (event->reason() == QContextMenuEvent::Keyboard) {
        const QModelIndex current = currentIndex();
        if (current.isValid()) {
            const QRect cell = visualRect(current);
            emit menuRequested(m_model->trackAt(current.row()),
                               viewport()->mapToGlobal(QPoint(cell.left() + 60, cell.center().y())),
                               current.row());
            return;
        }
    }
    const QModelIndex index = indexAt(event->pos());
    if (index.isValid()) {
        emit menuRequested(m_model->trackAt(index.row()), event->globalPos(), index.row());
        return;
    }
    QTableView::contextMenuEvent(event);
}
