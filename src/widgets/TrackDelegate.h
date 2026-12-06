#pragma once

#include <QStyledItemDelegate>

class TrackDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    explicit TrackDelegate(QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    static QRect heartRect(const QRect &cellRect);
    static QRect menuRect(const QRect &cellRect);
};
