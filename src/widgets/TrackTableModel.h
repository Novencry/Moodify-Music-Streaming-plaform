#pragma once

#include "Track.h"

#include <QAbstractTableModel>
#include <QVector>

class TrackTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column { IndexColumn, TitleColumn, AlbumColumn, DateColumn, DurationColumn, ColumnCount };
    enum Roles { TrackRole = Qt::UserRole + 1 };

    explicit TrackTableModel(QObject *parent = nullptr);

    void setTracks(const QVector<Track> &tracks);
    void setTracks(QVector<Track> &&tracks);
    const QVector<Track> &tracks() const { return m_tracks; }
    const Track &trackAt(int row) const { return m_tracks.at(row); }
    // Whether any track carries the value: an all-empty column is hidden
    // instead of shown as a blank header over blank cells.
    bool hasAlbums() const { return m_hasAlbums; }
    bool hasDatesAdded() const { return m_hasDatesAdded; }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

private:
    void indexColumnContent();

    QVector<Track> m_tracks;
    bool m_hasAlbums = false;
    bool m_hasDatesAdded = false;
};
