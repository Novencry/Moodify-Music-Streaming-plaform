#include "LibrarySidebar.h"

#include "ArtworkCache.h"
#include "LocalLibrary.h"

#include "Theme.h"

#include <QComboBox>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>


using namespace moodify;
namespace {

enum LibraryRole {
    TitleRole = Qt::UserRole + 1,
    SubtitleRole,
    CoverKeyRole,
    Color1Role,
    Color2Role,
    PinRole,
    CircularRole,
    KindRole,
    IdRole,
    RemoteIdRole
};

class LibraryDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);

        // Reference-style frosted rows: translucent pill when selected,
        // softer wash on hover, small cover, generous padding.
        const QRect row = option.rect;
        const QRect pill = row.adjusted(6, 3, -6, -3);
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        if (selected || hovered) {
            QPainterPath path;
            path.addRoundedRect(QRectF(pill), 12, 12);
            painter->fillPath(path, QColor(255, 255, 255, selected ? 36 : 18));
            painter->setPen(QColor(255, 255, 255, selected ? 60 : 30));
            painter->drawLine(pill.left() + 12, pill.top() + 1, pill.right() - 12,
                              pill.top() + 1);
            painter->setPen(Qt::NoPen);
        }

        const QRect cover(pill.left() + 8, row.center().y() - 18, 36, 36);
        const QString key = index.data(CoverKeyRole).toString();
        const QColor c1 = index.data(Color1Role).value<QColor>();
        const QColor c2 = index.data(Color2Role).value<QColor>();
        const bool circular = index.data(CircularRole).toBool();

        QPainterPath clip;
        if (circular)
            clip.addEllipse(QRectF(cover));
        else
            clip.addRoundedRect(QRectF(cover), 8, 8);
        painter->save();
        painter->setClipPath(clip);
        painter->drawPixmap(cover, Theme::cover(key, c1, c2, 36));
        painter->restore();

        const int x = cover.right() + 12;
        const int width = pill.right() - x - 24;
        const QString titleText = index.data(TitleRole).toString();
        const QString subtitleText = index.data(SubtitleRole).toString();
        // Soft dark shadow keeps text readable over bright frosted art.
        painter->setFont(Theme::font(13, QFont::DemiBold));
        painter->setPen(QColor(0, 0, 0, 110));
        painter->drawText(QRect(x, row.center().y() - 14, width, 18),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(titleText, Qt::ElideRight, width));
        painter->setPen(Theme::text());
        painter->drawText(QRect(x, row.center().y() - 15, width, 18),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(titleText, Qt::ElideRight, width));
        painter->setFont(Theme::font(11));
        painter->setPen(QColor(0, 0, 0, 110));
        painter->drawText(QRect(x, row.center().y() + 4, width, 16),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(subtitleText, Qt::ElideRight, width));
        painter->setPen(Theme::muted());
        painter->drawText(QRect(x, row.center().y() + 3, width, 16),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(subtitleText, Qt::ElideRight, width));

        if (index.data(PinRole).toBool()) {
            const QPixmap pin = Theme::iconPixmap(QStringLiteral("pin"), Theme::muted(), 13);
            painter->drawPixmap(pill.right() - 20, row.center().y() - 6, pin);
        }

        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        Q_UNUSED(option)
        Q_UNUSED(index)
        return QSize(0, 56);
    }
};

}

LibrarySidebar::LibrarySidebar(QWidget *parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("Sidebar"));
    setMinimumWidth(220);
    setMaximumWidth(420);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(8, 8, 8, 8);
    outer->setSpacing(0);

    m_content = new QWidget(this);
    auto *contentLayout = new QVBoxLayout(m_content);
    contentLayout->setContentsMargins(4, 4, 4, 4);
    contentLayout->setSpacing(8);

    // Header as a frosted profile-style chip (reference sidebar).
    auto *headerChip = new QFrame(m_content);
    headerChip->setObjectName(QStringLiteral("SidebarHeaderChip"));
    auto *header = new QHBoxLayout(headerChip);
    header->setContentsMargins(10, 6, 6, 6);
    header->setSpacing(2);
    auto *libraryButton = new QToolButton(headerChip);
    libraryButton->setObjectName(QStringLiteral("IconButton"));
    libraryButton->setIcon(Theme::icon(QStringLiteral("library"), Theme::text(), 20));
    libraryButton->setToolTip(QStringLiteral("Your Library"));
    auto *libraryLabel = new QLabel(QStringLiteral("Your Library"), headerChip);
    libraryLabel->setFont(Theme::font(15, QFont::Bold));
    auto *addButton = new QToolButton(headerChip);
    addButton->setObjectName(QStringLiteral("IconButton"));
    addButton->setIcon(Theme::icon(QStringLiteral("plus"), Theme::muted(), 18));
    addButton->setToolTip(QStringLiteral("Create playlist or folder"));
    auto *collapseButton = new QToolButton(headerChip);
    collapseButton->setObjectName(QStringLiteral("IconButton"));
    collapseButton->setIcon(Theme::icon(QStringLiteral("chevron-left"), Theme::muted(), 16));
    collapseButton->setToolTip(QStringLiteral("Collapse Your Library"));
    header->addWidget(libraryButton);
    header->addWidget(libraryLabel);
    header->addStretch(1);
    header->addWidget(addButton);
    header->addWidget(collapseButton);
    contentLayout->addWidget(headerChip);

    QMenu *addMenu = new QMenu(addButton);
    QAction *createPlaylist = addMenu->addAction(QStringLiteral("Create playlist"));
    addButton->setMenu(addMenu);
    addButton->setPopupMode(QToolButton::InstantPopup);
    connect(createPlaylist, &QAction::triggered, this,
            &LibrarySidebar::createLocalPlaylist);

    // Filter chips live in a wrapping grid: one row when the sidebar is
    // wide, 2x2 when narrow, so they are never clipped by the panel edge.
    m_chipsLayout = new QGridLayout;
    m_chipsLayout->setContentsMargins(0, 0, 0, 0);
    m_chipsLayout->setHorizontalSpacing(6);
    m_chipsLayout->setVerticalSpacing(6);
    auto makeChip = [this](const QString &text) {
        auto *chip = new QPushButton(text, m_content);
        chip->setProperty("chip", true);
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFixedHeight(28);
        chip->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(chip, &QPushButton::clicked, this, &LibrarySidebar::applyFilterState);
        m_chips.append(chip);
        return chip;
    };
    m_playlistsChip = makeChip(QStringLiteral("Playlists"));
    m_artistsChip = makeChip(QStringLiteral("Artists"));
    m_albumsChip = makeChip(QStringLiteral("Albums"));
    m_podcastsChip = makeChip(QStringLiteral("Podcasts"));
    contentLayout->addLayout(m_chipsLayout);
    relayoutChips();

    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(6);
    m_search = new QLineEdit(m_content);
    m_search->setObjectName(QStringLiteral("SidebarSearch"));
    m_search->setPlaceholderText(QStringLiteral("Search library"));
    m_search->setMinimumWidth(0);
    m_search->addAction(Theme::icon(QStringLiteral("search"), Theme::muted(), 14),
                        QLineEdit::LeadingPosition);
    m_search->setClearButtonEnabled(true);
    m_sort = new QComboBox(m_content);
    m_sort->addItems({QStringLiteral("Recents"), QStringLiteral("Recently Added"),
                      QStringLiteral("Alphabetical")});
    m_sort->setFixedWidth(112);
    searchRow->addWidget(m_search, 1);
    searchRow->addWidget(m_sort);
    contentLayout->addLayout(searchRow);

    m_list = new QListWidget(m_content);
    m_list->setItemDelegate(new LibraryDelegate(m_list));
    m_list->setMouseTracking(true);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setSpacing(0);
    contentLayout->addWidget(m_list, 1);

    // Footer create row (reference-style "+ Create playlist").
    auto *createButton = new QPushButton(
        Theme::icon(QStringLiteral("plus"), Theme::text(), 16),
        QStringLiteral("Create playlist"), m_content);
    createButton->setObjectName(QStringLiteral("SidebarCreate"));
    createButton->setCursor(Qt::PointingHandCursor);
    contentLayout->addWidget(createButton);
    connect(createButton, &QPushButton::clicked, addButton, [addButton] {
        addButton->showMenu();
    });

    m_rail = new QWidget(this);
    auto *railLayout = new QVBoxLayout(m_rail);
    railLayout->setContentsMargins(0, 4, 0, 4);
    railLayout->setSpacing(8);
    auto *railLibrary = new QToolButton(m_rail);
    railLibrary->setObjectName(QStringLiteral("IconButton"));
    railLibrary->setIcon(Theme::icon(QStringLiteral("library"), Theme::text(), 22));
    railLibrary->setToolTip(QStringLiteral("Your Library"));
    auto *railAdd = new QToolButton(m_rail);
    railAdd->setObjectName(QStringLiteral("IconButton"));
    railAdd->setIcon(Theme::icon(QStringLiteral("plus"), Theme::muted(), 18));
    auto *railExpand = new QToolButton(m_rail);
    railExpand->setObjectName(QStringLiteral("IconButton"));
    railExpand->setIcon(Theme::icon(QStringLiteral("chevron-right"), Theme::muted(), 16));
    railExpand->setToolTip(QStringLiteral("Expand Your Library"));
    railLayout->addWidget(railLibrary, 0, Qt::AlignHCenter);
    railLayout->addWidget(railAdd, 0, Qt::AlignHCenter);
    railLayout->addStretch(1);
    railLayout->addWidget(railExpand, 0, Qt::AlignHCenter);
    m_rail->hide();

    outer->addWidget(m_content);
    outer->addWidget(m_rail);

    connect(collapseButton, &QToolButton::clicked, this, [this] { setCollapsed(true); });
    connect(libraryButton, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    connect(railLibrary, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    connect(railExpand, &QToolButton::clicked, this, [this] { setCollapsed(false); });
    connect(m_search, &QLineEdit::textChanged, this, &LibrarySidebar::rebuildList);
    connect(m_sort, &QComboBox::currentIndexChanged, this, &LibrarySidebar::rebuildList);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const QString kind = item->data(KindRole).toString();
        const int id = item->data(IdRole).toInt();
        if (kind == QLatin1String("liked"))
            emit openLikedSongsRequested();
        else if (kind == QLatin1String("youtube-liked"))
            emit openYouTubeLikedRequested();
        else if (kind == QLatin1String("spotify"))
            emit openSpotifyPlaylistRequested(item->data(RemoteIdRole).toString());
        else if (kind == QLatin1String("saved-album"))
            emit openSavedAlbumRequested(item->data(TitleRole).toString());
        else if (kind == QLatin1String("saved-artist"))
            emit openSavedArtistRequested(item->data(TitleRole).toString());
        else if (kind == QLatin1String("saved-playlist")) {
            const QString packed = item->data(RemoteIdRole).toString();
            const QStringList parts = packed.split(QLatin1Char(':'));
            emit openSavedPlaylistRequested(parts.value(0), parts.value(1),
                                            item->data(TitleRole).toString());
        }
        else if (kind == QLatin1String("local-playlist"))
            emit openLocalPlaylistRequested(item->data(RemoteIdRole).toString().toInt());
        else if (kind == QLatin1String("artist"))
            emit openArtistRequested(id);
        else if (kind == QLatin1String("album"))
            emit openAlbumRequested(id);
        else
            emit openPlaylistRequested(id);
    });

    populateItems();
    reloadLocalPlaylists();
    connect(LocalLibrary::instance(), &LocalLibrary::libraryChanged, this,
            &LibrarySidebar::reloadLocalPlaylists);
}

void LibrarySidebar::populateItems()
{
    m_items.clear();

    // Only the pinned Liked Songs entry is seeded here; real playlists
    // (Spotify/YouTube/saved) are appended via setSpotifyLibrary() /
    // setYouTubeLibrary() / SavedLibrary. The former placeholder sample
    // playlists have been removed.
    m_items.append({QStringLiteral("Liked Songs"), QStringLiteral("Playlist"),
                    QStringLiteral("Liked Songs"), QColor("#1DB954"), QColor("#14532D"),
                    QStringLiteral("liked"), -1, true, false});






}

void LibrarySidebar::relayoutChips()
{
    if (!m_chipsLayout)
        return;

    const int available = m_content ? m_content->width() - 8 : width() - 24;
    const int columns = available >= 330 ? 4 : 2;
    if (columns == m_chipsColumns && m_chipsLayout->count() == m_chips.size())
        return;
    m_chipsColumns = columns;

    while (QLayoutItem *item = m_chipsLayout->takeAt(0))
        delete item;

    for (int i = 0; i < m_chips.size(); ++i)
        m_chipsLayout->addWidget(m_chips.at(i), i / columns, i % columns);
    for (int column = 0; column < 4; ++column)
        m_chipsLayout->setColumnStretch(column, column < columns ? 1 : 0);
}

void LibrarySidebar::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    relayoutChips();
}

void LibrarySidebar::reloadLocalPlaylists()
{
    removeSavedItemsOfKind(QStringLiteral("local-playlist"));

    for (const LocalPlaylist &playlist : LocalLibrary::instance()->playlists()) {
        const uint seed = uint(qHash(playlist.name));
        ItemData item;
        item.title = playlist.name;
        item.subtitle = playlist.trackCount > 0
            ? QStringLiteral("Playlist • %1 songs").arg(playlist.trackCount)
            : QStringLiteral("Playlist");
        item.coverKey = playlist.firstCoverKey.isEmpty() ? playlist.name
                                                         : playlist.firstCoverKey;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("local-playlist");
        item.remoteId = QString::number(playlist.id);
        m_items.append(item);
        if (!playlist.firstArtworkUrl.isEmpty())
            ArtworkCache::instance()->requestArtwork(item.coverKey,
                                                     playlist.firstArtworkUrl);
    }
    rebuildList();
}

void LibrarySidebar::createLocalPlaylist()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Create playlist"),
                                               QStringLiteral("Playlist name"),
                                               QLineEdit::Normal,
                                               QStringLiteral("My Playlist"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;

    const int id = LocalLibrary::instance()->createPlaylist(name);
    if (id > 0) {
        emit openLocalPlaylistRequested(id);
    } else {
        QMessageBox::warning(this, QStringLiteral("Create playlist"),
                             QStringLiteral("Could not create the playlist "
                                            "(local database unavailable)."));
    }
}

void LibrarySidebar::contextMenuEvent(QContextMenuEvent *event)
{
    QListWidgetItem *item = nullptr;
    if (m_list)
        item = m_list->itemAt(m_list->viewport()->mapFrom(this, event->pos()));

    if (item && item->data(KindRole) == QLatin1String("local-playlist")) {
        const int playlistId = item->data(RemoteIdRole).toString().toInt();
        const QString title = item->data(TitleRole).toString();

        QMenu menu(this);
        QAction *openAction = menu.addAction(QStringLiteral("Open"));
        QAction *renameAction = menu.addAction(QStringLiteral("Rename…"));
        menu.addSeparator();
        QAction *deleteAction = menu.addAction(QStringLiteral("Delete playlist"));

        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == openAction) {
            emit openLocalPlaylistRequested(playlistId);
        } else if (chosen == renameAction) {
            bool ok = false;
            const QString name = QInputDialog::getText(
                this, QStringLiteral("Rename playlist"), QStringLiteral("Playlist name"),
                QLineEdit::Normal, title, &ok);
            if (ok)
                LocalLibrary::instance()->renamePlaylist(playlistId, name);
        } else if (chosen == deleteAction) {
            const auto answer = QMessageBox::question(
                this, QStringLiteral("Delete playlist"),
                QStringLiteral("Delete \"%1\"? This cannot be undone.").arg(title));
            if (answer == QMessageBox::Yes)
                LocalLibrary::instance()->deletePlaylist(playlistId);
        }
        event->accept();
        return;
    }

    QFrame::contextMenuEvent(event);
}

void LibrarySidebar::applyFilterState()
{


    if (auto *chip = qobject_cast<QPushButton *>(sender()); chip && chip->isChecked()) {
        for (QPushButton *other : {m_playlistsChip, m_artistsChip, m_albumsChip, m_podcastsChip}) {
            if (other != chip)
                other->setChecked(false);
        }
    }
    rebuildList();
}

void LibrarySidebar::rebuildList()
{
    if (!m_list)
        return;

    QStringList kinds;
    if (m_playlistsChip->isChecked())


        kinds << QStringLiteral("playlist") << QStringLiteral("liked")
              << QStringLiteral("spotify") << QStringLiteral("youtube-liked")
              << QStringLiteral("saved-playlist") << QStringLiteral("local-playlist");
    if (m_artistsChip->isChecked())
        kinds << QStringLiteral("artist") << QStringLiteral("saved-artist");
    if (m_albumsChip->isChecked())
        kinds << QStringLiteral("album") << QStringLiteral("saved-album");
    if (m_podcastsChip->isChecked())
        kinds << QStringLiteral("podcast");

    const QString search = m_search ? m_search->text().trimmed() : QString();
    QVector<ItemData> filtered;
    for (const ItemData &item : m_items) {
        if (!kinds.isEmpty() && !kinds.contains(item.kind))
            continue;
        if (!search.isEmpty()
            && !item.title.contains(search, Qt::CaseInsensitive)
            && !item.subtitle.contains(search, Qt::CaseInsensitive))
            continue;
        filtered.append(item);
    }

    const int sortIndex = m_sort ? m_sort->currentIndex() : 0;
    std::stable_sort(filtered.begin(), filtered.end(), [sortIndex](const ItemData &a,
                                                                   const ItemData &b) {
        if (a.pinned != b.pinned)
            return a.pinned;
        if (sortIndex == 2)
            return a.title.localeAwareCompare(b.title) < 0;
        return false;
    });
    if (sortIndex == 1) {
        QVector<ItemData> pinned;
        QVector<ItemData> rest;
        for (const ItemData &item : filtered)
            (item.pinned ? pinned : rest).append(item);
        std::reverse(rest.begin(), rest.end());
        filtered = pinned + rest;
    }

    m_list->clear();
    for (const ItemData &item : filtered) {
        auto *listItem = new QListWidgetItem(m_list);
        listItem->setData(TitleRole, item.title);
        listItem->setData(SubtitleRole, item.subtitle);
        listItem->setData(CoverKeyRole, item.coverKey);
        listItem->setData(Color1Role, item.color1);
        listItem->setData(Color2Role, item.color2);
        listItem->setData(PinRole, item.pinned);
        listItem->setData(CircularRole, item.circular);
        listItem->setData(KindRole, item.kind);
        listItem->setData(IdRole, item.id);
        listItem->setData(RemoteIdRole, item.remoteId);
        listItem->setSizeHint(QSize(0, 56));
        listItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    }
}

void LibrarySidebar::removeSavedItemsOfKind(const QString &kind)
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == kind)
            m_items.removeAt(i);
    }
}

void LibrarySidebar::setSavedAlbums(const QVector<moodify::SavedAlbum> &albums)
{
    m_savedAlbums = albums;
    removeSavedItemsOfKind(QStringLiteral("saved-album"));
    for (const moodify::SavedAlbum &album : std::as_const(m_savedAlbums)) {
        const uint seed = uint(qHash(album.title + album.artist));
        ItemData item;
        item.title = album.title;
        item.subtitle = album.artist.isEmpty()
            ? QStringLiteral("Album")
            : QStringLiteral("Album • %1").arg(album.artist);
        item.coverKey = album.title;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-album");
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSavedArtists(const QStringList &artists)
{
    m_savedArtists = artists;
    removeSavedItemsOfKind(QStringLiteral("saved-artist"));
    for (const QString &name : std::as_const(m_savedArtists)) {
        const uint seed = uint(qHash(name));
        ItemData item;
        item.title = name;
        item.subtitle = QStringLiteral("Artist");
        item.coverKey = name;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-artist");
        item.circular = true;
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSavedPlaylists(const QVector<moodify::SavedPlaylist> &playlists)
{
    m_savedPlaylists = playlists;
    removeSavedItemsOfKind(QStringLiteral("saved-playlist"));
    for (const moodify::SavedPlaylist &playlist : std::as_const(m_savedPlaylists)) {
        if (playlist.kind == QLatin1String("youtube") && playlist.id == QLatin1String("liked"))
            continue;
        const uint seed = uint(qHash(playlist.title));
        ItemData item;
        item.title = playlist.title;
        item.subtitle = playlist.kind == QLatin1String("spotify")
            ? QStringLiteral("Playlist • Spotify")
            : playlist.kind == QLatin1String("youtube")
                ? QStringLiteral("Playlist • YouTube")
                : QStringLiteral("Playlist");
        item.coverKey = playlist.title;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-playlist");
        item.remoteId = playlist.kind + QLatin1Char(':') + playlist.id;
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSpotifyLibrary(const QVector<RemotePlaylist> &playlists)
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const QString kind = m_items.at(i).kind;
        if (kind == QLatin1String("playlist") || kind == QLatin1String("spotify"))
            m_items.removeAt(i);
    }

    for (const RemotePlaylist &playlist : playlists) {
        const uint seed = uint(qHash(playlist.name));
        ItemData item;
        item.title = playlist.name;
        item.subtitle = playlist.trackCount > 0
            ? QStringLiteral("Playlist • %1 songs").arg(playlist.trackCount)
            : QStringLiteral("Playlist");
        if (!playlist.owner.isEmpty())
            item.subtitle += QStringLiteral(" • ") + playlist.owner;
        item.coverKey = playlist.name;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("spotify");
        item.remoteId = playlist.id;
        m_items.append(item);
        ArtworkCache::instance()->requestArtwork(playlist.name, playlist.imageUrl);
    }
    rebuildList();
}

void LibrarySidebar::setYouTubeLikedAvailable(bool available)
{
    if (m_youtubeAvailable == available)
        return;
    m_youtubeAvailable = available;

    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == QLatin1String("youtube-liked"))
            m_items.removeAt(i);
    }
    if (available) {
        ItemData item;
        item.title = QStringLiteral("Liked Videos");
        item.subtitle = QStringLiteral("YouTube");
        item.coverKey = QStringLiteral("Liked Videos");
        item.color1 = QColor("#DC2626");
        item.color2 = QColor("#7F1D1D");
        item.kind = QStringLiteral("youtube-liked");
        item.pinned = true;
        m_items.insert(qMin(1, m_items.size()), item);
    }
    rebuildList();
}

void LibrarySidebar::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;

    m_content->setVisible(!collapsed);
    m_rail->setVisible(collapsed);

    if (collapsed) {
        setMinimumWidth(72);
        setMaximumWidth(72);
    } else {
        setMinimumWidth(220);
        setMaximumWidth(420);
    }

    if (auto *splitter = qobject_cast<QSplitter *>(parentWidget())) {
        QList<int> sizes = splitter->sizes();
        if (!sizes.isEmpty()) {
            const int delta = (collapsed ? 72 : 300) - sizes.first();
            sizes[0] = collapsed ? 72 : 300;
            if (sizes.size() > 1)
                sizes[1] = qMax(200, sizes[1] - delta);
            splitter->setSizes(sizes);
        }
    }
}
