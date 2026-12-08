#include "TrackTableModel.h"

TrackTableModel::TrackTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

void TrackTableModel::setTracks(const QVector<Track> &tracks)
{
    beginResetModel();
    m_tracks = tracks;
    indexColumnContent();
    endResetModel();
}

void TrackTableModel::setTracks(QVector<Track> &&tracks)
{
    beginResetModel();
    m_tracks = std::move(tracks);
    indexColumnContent();
    endResetModel();
}

void TrackTableModel::indexColumnContent()
{
    m_hasAlbums = false;
    m_hasDatesAdded = false;
    for (Track &track : m_tracks) {
        ensureDisplayData(track);
        m_hasAlbums = m_hasAlbums || !track.album.isEmpty();
        m_hasDatesAdded = m_hasDatesAdded || !track.dateAdded.isEmpty();
    }
}

int TrackTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_tracks.size();
}

int TrackTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant TrackTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_tracks.size())
        return {};

    const Track &track = m_tracks.at(index.row());
    if (role == TrackRole)
        return QVariant::fromValue(track);

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case IndexColumn:
            return index.row() + 1;
        case TitleColumn:
            return track.title;
        case AlbumColumn:
            return track.album;
        case DateColumn:
            return track.dateAdded;
        case DurationColumn:
            return formatDuration(track.durationSec);
        default:
            break;
        }
    }
    if (role == Qt::ToolTipRole)
        return track.title + QStringLiteral(" • ") + track.artist;
    return {};
}

QVariant TrackTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal)
        return {};
    if (role == Qt::TextAlignmentRole) {
        // Match the row layout (see TrackDelegate): row numbers are
        // centered, durations are right-aligned, the rest left-aligned.
        if (section == DurationColumn)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        if (section == IndexColumn)
            return int(Qt::AlignCenter);
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (role != Qt::DisplayRole)
        return {};
    switch (section) {
    case IndexColumn:
        return QStringLiteral("#");
    case TitleColumn:
        return QStringLiteral("Title");
    case AlbumColumn:
        return QStringLiteral("Album");
    case DateColumn:
        return QStringLiteral("Date added");
    case DurationColumn:
        return QStringLiteral("Duration");
    default:
        return {};
    }
}
