#include "LibrarySidebar.h"
#include "AppContext.h"
#include "LibrarySidebar_p.h"

#include "ArtworkCache.h"
#include "LocalFileImporter.h"
#include "LocalLibrary.h"
#include "DiscordRemote.h"
#include "Backend.h"
#include "ModalDialog.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SpotifyClient.h"
#include "YtDlp.h"

#include "Theme.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QAbstractButton>
#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QParallelAnimationGroup>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPropertyAnimation>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using namespace moodify;
using namespace moodify::detail;

namespace {
const QString kSortKey = QStringLiteral("moodify/library/sort");
}

LibrarySidebar::LibrarySidebar(moodify::AppContext &context, QWidget *parent)
    : QFrame(parent)
    , m_context(context)
{
    setObjectName(QStringLiteral("Sidebar"));
    // Required for the QSS sanded-glass background to paint at all.
    setAttribute(Qt::WA_StyledBackground);
    // (sanded-glass background comes from the app stylesheet)
    setMinimumWidth(kMinWidth);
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
    libraryButton->setIcon(Theme::icon(QStringLiteral("library"), Theme::panelText(libraryButton), 20));
    libraryButton->setToolTip(tr("Your Library"));
    auto *libraryLabel = new QLabel(QStringLiteral("Your Library"), headerChip);
    libraryLabel->setFont(Theme::font(15, QFont::Bold));
    auto *addButton = new QToolButton(headerChip);
    addButton->setObjectName(QStringLiteral("IconButton"));
    addButton->setIcon(Theme::icon(QStringLiteral("plus"), Theme::panelMuted(addButton), 18));
    addButton->setToolTip(tr("Create playlist or folder"));
    addButton->setCheckable(true);
    auto *collapseButton = new QToolButton(headerChip);
    collapseButton->setObjectName(QStringLiteral("IconButton"));
    collapseButton->setIcon(Theme::icon(QStringLiteral("chevron-left"), Theme::panelMuted(collapseButton), 16));
    collapseButton->setToolTip(tr("Collapse Your Library"));
    header->addWidget(libraryButton);
    header->addWidget(libraryLabel);
    header->addStretch(1);
    header->addWidget(addButton);
    header->addWidget(collapseButton);
    contentLayout->addWidget(headerChip);

    connect(addButton, &QToolButton::clicked, this, [this, addButton] {
        showCreateMenu(addButton);
    });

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
        chip->setFixedHeight(Theme::scaled(32));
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

    const auto playDj = [this] {
        // The second click of a double-click does not start over.
        if (!m_djClock.isValid() || m_djClock.elapsed() > QApplication::doubleClickInterval())
            emit playDjRequested();
        m_djClock.start();
    };
    auto *djButton = new QPushButton(
        Theme::icon(QStringLiteral("play"), Theme::panelText(m_content), 16), tr("DJ"), m_content);
    djButton->setObjectName(QStringLiteral("SidebarDj"));
    djButton->setProperty("chip", true);
    djButton->setCursor(Qt::PointingHandCursor);
    djButton->setFixedHeight(Theme::scaled(32));
    djButton->setToolTip(tr("Play random songs picked from your listening"));
    connect(djButton, &QPushButton::clicked, this, playDj);
    contentLayout->addWidget(djButton);

    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(6);
    m_search = new QLineEdit(m_content);
    m_search->setObjectName(QStringLiteral("SidebarSearch"));
    m_search->setPlaceholderText(tr("Search library"));
    m_search->setMinimumWidth(0);
    m_search->addAction(Theme::icon(QStringLiteral("search"), Theme::panelMuted(m_search), 14),
                        QLineEdit::LeadingPosition);
    m_search->setClearButtonEnabled(true);
    m_sort = new QComboBox(m_content);
    m_sort->addItems({QStringLiteral("Recents"), QStringLiteral("Recently Added"),
                      QStringLiteral("Alphabetical"), tr("Custom")});
    m_sort->setCurrentIndex(
        qBound(0, QSettings().value(kSortKey).toInt(), m_sort->count() - 1));
    m_sort->setFixedWidth(72 + Theme::scaled(40));
    searchRow->addWidget(m_search, 1);
    searchRow->addWidget(m_sort);
    contentLayout->addLayout(searchRow);

    m_list = new QListWidget(m_content);
    m_list->setItemDelegate(new LibraryDelegate(m_context.artworkCache, m_list));
    m_list->setMouseTracking(true);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setSpacing(0);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    m_list->setDragDropOverwriteMode(false);
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this,
            [this](const QModelIndex &, int start, int, const QModelIndex &, int row) {
                onRowMoved(row > start ? row - 1 : row);
            });
    contentLayout->addWidget(m_list, 1);

    // Footer create row (reference-style "+ Create playlist").
    auto *createButton = new QPushButton(
        Theme::icon(QStringLiteral("plus"), Theme::panelText(m_content), 16),
        QStringLiteral("Create playlist"), m_content);
    createButton->setObjectName(QStringLiteral("SidebarCreate"));
    createButton->setCursor(Qt::PointingHandCursor);
    createButton->setCheckable(true);
    // Trailing chevron affordance: this button opens the create dropdown.
    auto *createLayout = new QHBoxLayout(createButton);
    createLayout->setContentsMargins(0, 0, 10, 0);
    createLayout->addStretch(1);
    auto *chevron = new QLabel(createButton);
    chevron->setPixmap(Theme::iconPixmap(QStringLiteral("chevron-down"),
                                         Theme::panelMuted(createButton), 12));
    chevron->setAttribute(Qt::WA_TransparentForMouseEvents);
    createLayout->addWidget(chevron);
    contentLayout->addWidget(createButton);
    connect(createButton, &QPushButton::clicked, this, [this, createButton] {
        showCreateMenu(createButton);
    });

    m_rail = new QWidget(this);
    auto *railLayout = new QVBoxLayout(m_rail);
    railLayout->setContentsMargins(0, 4, 0, 4);
    railLayout->setSpacing(8);
    auto *railLibrary = new QToolButton(m_rail);
    railLibrary->setObjectName(QStringLiteral("IconButton"));
    railLibrary->setIcon(Theme::icon(QStringLiteral("library"), Theme::panelText(railLibrary), 22));
    railLibrary->setToolTip(tr("Your Library"));
    auto *railAdd = new QToolButton(m_rail);
    railAdd->setObjectName(QStringLiteral("IconButton"));
    railAdd->setIcon(Theme::icon(QStringLiteral("plus"), Theme::panelMuted(railAdd), 18));
    railAdd->setCheckable(true);
    auto *railDj = new QToolButton(m_rail);
    railDj->setObjectName(QStringLiteral("IconButton"));
    railDj->setIcon(Theme::icon(QStringLiteral("play"), Theme::panelMuted(railDj), 18));
    railDj->setToolTip(djButton->toolTip());
    railDj->setAccessibleName(djButton->text());
    connect(railDj, &QToolButton::clicked, this, playDj);
    auto *railExpand = new QToolButton(m_rail);
    railExpand->setObjectName(QStringLiteral("IconButton"));
    railExpand->setIcon(Theme::icon(QStringLiteral("chevron-right"), Theme::panelMuted(railExpand), 16));
    railExpand->setToolTip(tr("Expand Your Library"));
    railLayout->addWidget(railLibrary, 0, Qt::AlignHCenter);
    railLayout->addWidget(railAdd, 0, Qt::AlignHCenter);
    railLayout->addWidget(railDj, 0, Qt::AlignHCenter);
    railLayout->addStretch(1);
    railLayout->addWidget(railExpand, 0, Qt::AlignHCenter);
    m_rail->hide();

    outer->addWidget(m_content);
    outer->addWidget(m_rail);

    connect(collapseButton, &QToolButton::clicked, this, [this] { setCollapsed(true); });
    connect(libraryButton, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    connect(railLibrary, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    connect(railExpand, &QToolButton::clicked, this, [this] { setCollapsed(false); });
    connect(railAdd, &QToolButton::clicked, this, [this, railAdd] {
        showCreateMenu(railAdd);
    });
    connect(m_search, &QLineEdit::textChanged, this, &LibrarySidebar::rebuildList);
    connect(m_sort, &QComboBox::currentIndexChanged, this, [this](int mode) {
        QSettings().setValue(kSortKey, mode);
        rebuildList();
    });
    // Folders rename inline in the row (same as playlist titles in the
    // playlist header): double-click a folder to edit its name.
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item->data(KindRole).toString() == QLatin1String("local-folder"))
            startFolderRename(item->data(FolderIdRole).toInt());
    });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const QString kind = item->data(KindRole).toString();
        const int id = item->data(IdRole).toInt();
        if (kind == QLatin1String("liked"))
            emit openLikedSongsRequested();
        else if (kind == QLatin1String("downloaded"))
            emit openDownloadedRequested();
        else if (kind == QLatin1String("podcasts"))
            emit openPodcastsRequested();
        else if (kind == QLatin1String("spotify-liked"))
            emit openSpotifyLikedSongsRequested();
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
        else if (kind == QLatin1String("local-folder")) {
            const int folderId = item->data(FolderIdRole).toInt();
            if (m_expandedFolders.contains(folderId))
                m_expandedFolders.remove(folderId);
            else
                m_expandedFolders.insert(folderId);
            rebuildList();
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
    connect(&m_context.localLibrary, &LocalLibrary::libraryChanged, this,
            &LibrarySidebar::reloadLocalPlaylists);

    SpotifyClient *spotify = m_context.backend.spotify();
    connect(spotify, &SpotifyClient::playlistImported, this,
            [this](const QString &title, const QString &coverUrl, const QVector<Track> &tracks,
                   bool capped) {
                if (!m_importingSpotify)
                    return;
                finishSpotifyImport();

                QString name = title.trimmed();
                if (name.isEmpty())
                    name = QStringLiteral("Spotify playlist");
                const int playlistId = m_context.localLibrary.createPlaylist(name, coverUrl);
                if (playlistId <= 0) {
                    ModalDialog::inform(this, tr("Import from Spotify"),
                                        tr("Could not create the playlist "
                                                       "(local database unavailable)."));
                    return;
                }

                const int added = m_context.localLibrary.addTracks(playlistId, tracks);
                if (added == 0) {
                    m_context.localLibrary.deletePlaylist(playlistId);
                    ModalDialog::inform(this, tr("Import from Spotify"),
                                        tr("No songs could be added to the playlist."));
                    return;
                }
                emit openLocalPlaylistRequested(playlistId);

                QStringList withoutArtwork;
                for (const Track &track : tracks) {
                    if (track.artworkUrl.isEmpty())
                        withoutArtwork << track.id;
                }
                m_context.backend.spotify()->resolveTrackArtwork(
                    withoutArtwork,
                    [playlistId, &library = m_context.localLibrary](
                        const QHash<QString, QString> &found) {
                        library.setTrackArtwork(playlistId, found);
                    });

                const int skipped = int(tracks.size()) - added;
                const QString summary =
                    skipped > 0 ? tr("Songs imported: %1. Repeats skipped: %2.").arg(added).arg(skipped)
                                : tr("Songs imported: %1.").arg(added);
                if (!capped) {
                    emit m_context.playerController.noticeShown(summary);
                    return;
                }
                const bool openSettings = ModalDialog::confirm(
                    this, tr("Only the first %1 songs").arg(SpotifyClient::kEmbedTrackCap),
                    tr("Without a Spotify sign-in, Moodify can read only the first %1 songs "
                       "of a playlist, so this one may be missing some.")
                            .arg(SpotifyClient::kEmbedTrackCap)
                        + QStringLiteral("\n\n") + summary,
                    tr("Connect Spotify"));
                if (openSettings) {
                    emit Navigation::instance()->openSettingsRequested();
                    if (auto *search = window()->findChild<QLineEdit *>(QStringLiteral("SettingsSearch")))
                        search->setText(QStringLiteral("spotify"));
                }
            });
    connect(spotify, &SpotifyClient::playlistImportFailed, this,
            [this](const QString &error) {
                if (!m_importingSpotify)
                    return;
                finishSpotifyImport();
                ModalDialog::inform(this, tr("Import from Spotify"), error);
            });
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




void LibrarySidebar::showCreateMenu(QWidget *anchor)
{
    if (!anchor)
        return;

    // Dropdown toggle: clicking the anchor while its popover is open
    // closes it. A click on the anchor also closes a Qt::Popup window
    // first (press outside) and then delivers `clicked`, which would
    // immediately reopen it; suppress that reopen within 300 ms of a
    // close triggered from the same anchor.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_createPopover) {
        m_createPopover->close();
        return;
    }
    if (anchor == m_createMenuAnchor && now - m_createMenuClosedMs < 300)
        return;

    auto *popover = new CreateMenuPopover(this);
    popover->setFixedWidth(300);
    m_createPopover = popover;
    m_createMenuAnchor = anchor;
    if (auto *button = qobject_cast<QAbstractButton *>(anchor)) {
        button->setCheckable(true);
        button->setChecked(true);
    }
    connect(popover, &QObject::destroyed, this, [this, anchor] {
        m_createMenuClosedMs = QDateTime::currentMSecsSinceEpoch();
        if (auto *button = qobject_cast<QAbstractButton *>(anchor))
            button->setChecked(false);
    });

    const auto wrap = [this, popover](const std::function<void()> &action) {
        return std::function<void()>([this, popover, action] {
            popover->close();
            // Run the action on the next event-loop pass, after the
            // popover (WA_DeleteOnClose) is actually destroyed: creating
            // the folder's inline editor in the same beat as the close
            // let the popover's deferred deletion steal focus back from
            // the editor, instantly committing it with the default name.
            QTimer::singleShot(0, this, [action] {
                if (action)
                    action();
            });
        });
    };
    popover->onExpand = wrap([this] { createLocalPlaylist(); });

    const auto addRow = [this, popover, &wrap](const QString &icon, const QColor &color,
                                               const QString &title, const QString &subtitle,
                                               const QString &badge,
                                               const std::function<void()> &action) {
        auto *row = new CreateMenuRow(icon, color, title, subtitle, badge, popover);
        row->onActivated = wrap(action);
        popover->addRow(row);
    };

    addRow(QStringLiteral("music"), Theme::green(),
           QStringLiteral("Playlist"), QStringLiteral("Create a playlist with songs or episodes"),
           QString(), [this] { createLocalPlaylist(); });
    addRow(QStringLiteral("friends"), QColor(0x1D, 0x1D, 0x1F), QStringLiteral("Blend"),
           QStringLiteral("Your top tracks, mixed with trending"), QString(),
           [this] { createBlendPlaylist(); });
    addRow(QStringLiteral("spotify"), Theme::green(),
           QStringLiteral("Import from Spotify"), QStringLiteral("Paste a Spotify playlist link"),
           QString(), [this] { importSpotifyPlaylist(); });
    popover->addDivider();
    addRow(QStringLiteral("folder"), QColor(0x1D, 0x1D, 0x1F), QStringLiteral("Folder"),
           QStringLiteral("Organize your playlists"), QString(),
           [this] { createFolder(); });
    addRow(QStringLiteral("download"), QColor(0x1D, 0x1D, 0x1F),
           QStringLiteral("Import playlist (.m3u)"),
           QStringLiteral("Load an .m3u file into a new playlist"), QString(),
           [this] { importM3uPlaylist(); });
    addRow(QStringLiteral("download"), QColor(0x1D, 0x1D, 0x1F),
           QStringLiteral("Import shared playlist"),
           QStringLiteral("Load a .moodify-playlist file"), QString(),
           [this] { importSharedPlaylistFile(); });
    addRow(QStringLiteral("share"), QColor(0x1D, 0x1D, 0x1F),
           QStringLiteral("Import from share link"),
           QStringLiteral("Paste a moodify:// playlist link"), QString(),
           [this] { importSharedPlaylistLink(); });
    popover->addStretchAtEnd();

    // Measure the laid-out geometry at a generous height (surplus goes to
    // the trailing stretch), then fix the popover to the Folder row's
    // bottom edge. The last layout item is the stretch spacer, so the
    // Folder row is count()-2.
    popover->resize(300, 480);
    popover->layout()->activate();
    const QLayoutItem *lastRow =
        popover->layout()->itemAt(popover->layout()->count() - 2);
    const int popoverHeight = lastRow->geometry().bottom() + 1
        + popover->layout()->contentsMargins().bottom() + (Theme::minimal() ? 0 : 4);
    popover->setFixedSize(Theme::scaled(300), popoverHeight);

    QPoint pos = anchor->mapToGlobal(QPoint(0, anchor->height() + 8));
    // Keep the popover inside the app window (not just on screen), hugging
    // the sidebar side: clamp to the window frame with an 8px inset, and
    // flip above the anchor when it would overflow the bottom.
    const QRect bounds = window()->frameGeometry().adjusted(8, 8, -8, -8);
    pos.setX(qBound(bounds.left(), pos.x(), bounds.right() - popover->width()));
    if (pos.y() + popover->height() > bounds.bottom())
        pos.setY(qMax(bounds.top(),
                      anchor->mapToGlobal(QPoint(0, 0)).y() - popover->height() - 8));
    const bool opensUpward = pos.y() < anchor->mapToGlobal(QPoint(0, 0)).y();
    // Capture what's behind the popover (before it shows) and blur it for
    // the frosted-glass backdrop.
    if (QScreen *screen = Theme::minimal() ? nullptr : QGuiApplication::screenAt(pos)) {
        const qreal dpr = screen->devicePixelRatio();
        const QPixmap shot = screen->grabWindow(
            0, int(pos.x() * dpr), int(pos.y() * dpr),
            int(popover->width() * dpr), int(popover->height() * dpr));
        if (!shot.isNull())
            popover->setFrostedBackdrop(frostedGlassCapture(shot));
    }
    popover->move(pos);
    popover->animateOpen(pos, opensUpward);
    popover->show();
    popover->raise();
}

void LibrarySidebar::contextMenuEvent(QContextMenuEvent *event)
{
    QListWidgetItem *item = nullptr;
    if (m_list)
        item = m_list->itemAt(m_list->viewport()->mapFrom(this, event->pos()));

    if (!item) {
        QFrame::contextMenuEvent(event);
        return;
    }
    const QString key = item->data(KeyRole).toString();
    const bool pinned = item->data(PinRole).toBool();
    const auto addPinAction = [this, key, pinned](QMenu &menu) {
        QAction *action = menu.addAction(pinned ? tr("Unpin") : tr("Pin to top"));
        connect(action, &QAction::triggered, this, [this, key, pinned] {
            m_order.setPinned(key, !pinned);
            rebuildListInPlace();
        });
    };

    if (item->data(KindRole) == QLatin1String("local-folder")) {
        const int folderId = item->data(FolderIdRole).toInt();
        const bool expanded = m_expandedFolders.contains(folderId);

        QMenu menu(this);
        QAction *toggleAction = menu.addAction(expanded ? QStringLiteral("Collapse folder")
                                                         : QStringLiteral("Expand folder"));
        addPinAction(menu);
        menu.addSeparator();
        QAction *deleteAction = menu.addAction(tr("Delete folder"));

        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == toggleAction) {
            if (expanded)
                m_expandedFolders.remove(folderId);
            else
                m_expandedFolders.insert(folderId);
            rebuildList();
        } else if (chosen == deleteAction) {
            // No confirmation dialog: delete immediately (playlists inside
            // the folder become unfiled, per LocalLibrary::deleteFolder).
            m_expandedFolders.remove(folderId);
            m_context.localLibrary.deleteFolder(folderId);
        }
        event->accept();
        return;
    }

    if (item->data(KindRole) == QLatin1String("local-playlist")) {
        const int playlistId = item->data(RemoteIdRole).toString().toInt();

        // Renaming lives only in the playlist header (inline editor);
        // there is intentionally no rename action here.
        QMenu menu(this);
        QAction *openAction = menu.addAction(tr("Open"));
        addPinAction(menu);

        QMenu *moveMenu = menu.addMenu(tr("Move to folder"));
        QAction *noneAction = moveMenu->addAction(tr("None"));
        connect(noneAction, &QAction::triggered, this, [this, playlistId] {
            m_context.localLibrary.setPlaylistFolder(playlistId, 0);
        });
        for (const LocalFolder &folder : m_context.localLibrary.folders()) {
            QAction *folderAction = moveMenu->addAction(folder.name);
            connect(folderAction, &QAction::triggered, this,
                    [this, playlistId, folderId = folder.id] {
                        m_expandedFolders.insert(folderId);
                        m_context.localLibrary.setPlaylistFolder(playlistId, folderId);
                    });
        }

        QAction *exportAction = menu.addAction(tr("Export as .m3u"));
        // The bot joins the voice channel you are in and plays the playlist.
        QAction *discordAction = nullptr;
        if (m_context.backend.discordRemote() && DiscordRemote::isAvailable())
            discordAction = menu.addAction(tr("Play in Discord"));

        menu.addSeparator();
        QAction *deleteAction = menu.addAction(tr("Delete playlist"));

        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == openAction) {
            emit openLocalPlaylistRequested(playlistId);
        } else if (chosen == exportAction) {
            exportM3uPlaylist(playlistId);
        } else if (chosen && chosen == discordAction) {
            const QVector<Track> tracks = m_context.localLibrary.tracks(playlistId);
            if (tracks.isEmpty())
                emit m_context.playerController.noticeShown(tr("This playlist is empty."));
            else
                // Like local playback: shuffle starts on a random song.
                m_context.backend.discordRemote()->play(tracks, -1,
                                                        m_context.playerController.shuffleEnabled());
        } else if (chosen == deleteAction) {
            // No confirmation dialog: delete immediately.
            m_context.localLibrary.deletePlaylist(playlistId);
        }
        event->accept();
        return;
    }

    QMenu menu(this);
    addPinAction(menu);
    menu.exec(event->globalPos());
    event->accept();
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
              << QStringLiteral("spotify-liked") << QStringLiteral("spotify")
              << QStringLiteral("youtube-liked")
              << QStringLiteral("saved-playlist") << QStringLiteral("local-playlist")
              << QStringLiteral("local-folder");
    if (m_artistsChip->isChecked())
        kinds << QStringLiteral("artist") << QStringLiteral("saved-artist");
    if (m_albumsChip->isChecked())
        kinds << QStringLiteral("album") << QStringLiteral("saved-album");
    if (m_podcastsChip->isChecked())
        kinds << QStringLiteral("podcasts");

    const QString search = m_search ? m_search->text().trimmed() : QString();
    QVector<ItemData> filtered;
    for (const ItemData &item : pinnedItems()) {
        if (!kinds.isEmpty() && !kinds.contains(item.kind))
            continue;
        // Nothing in there yet: only shown when asked for.
        if (item.isEmpty && !item.pinned && kinds.isEmpty() && search.isEmpty())
            continue;
        if (item.isInFolder() && search.isEmpty() && !m_expandedFolders.contains(item.folderId))
            continue;
        if (!search.isEmpty()
            && !item.title.contains(search, Qt::CaseInsensitive)
            && !item.subtitle.contains(search, Qt::CaseInsensitive))
            continue;
        filtered.append(item);
    }

    m_list->clear();
    for (const ItemData &item : arranged(filtered)) {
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
        listItem->setData(FolderIdRole,
                          item.isInFolder() || item.kind == QLatin1String("local-folder") ? item.folderId : 0);
        listItem->setData(KeyRole, item.key());
        listItem->setSizeHint(QSize(0, 56));
        listItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
    }
}

QString LibrarySidebar::ItemData::key() const
{
    if (!remoteId.isEmpty())
        return kind + QLatin1Char(':') + remoteId;
    // Saved albums and artists have no id; the built-in entries are one of a kind.
    if (kind.startsWith(QLatin1String("saved-")))
        return kind + QLatin1Char(':') + title;
    return kind;
}

bool LibrarySidebar::ItemData::isInFolder() const
{
    return kind == QLatin1String("local-playlist") && folderId > 0 && !pinned;
}

QVector<LibrarySidebar::ItemData> LibrarySidebar::pinnedItems() const
{
    QVector<ItemData> items = m_items;
    for (ItemData &item : items)
        item.pinned = m_order.isPinned(item.key(), item.pinned);
    return items;
}

QVector<LibrarySidebar::ItemData> LibrarySidebar::arranged(const QVector<ItemData> &items) const
{
    // Folder children stay directly after their folder: only top-level
    // entries (including children whose folder is filtered out) are sorted.
    QSet<int> folders;
    for (const ItemData &item : items) {
        if (item.kind == QLatin1String("local-folder"))
            folders.insert(item.folderId);
    }
    QVector<ItemData> topLevel;
    QHash<int, QVector<ItemData>> folderChildren;
    for (const ItemData &item : items) {
        if (item.isInFolder() && folders.contains(item.folderId))
            folderChildren[item.folderId].append(item);
        else
            topLevel.append(item);
    }

    const auto sortItems = [this](QVector<ItemData> &list) {
        switch (m_sort->currentIndex()) {
        case RecentlyAddedSort:
            std::reverse(list.begin(), list.end());
            // Pins keep their own order.
            std::reverse(std::stable_partition(list.begin(), list.end(),
                                               [](const ItemData &item) { return !item.pinned; }),
                         list.end());
            break;
        case AlphabeticalSort:
            std::stable_sort(list.begin(), list.end(), [](const ItemData &a, const ItemData &b) {
                return a.title.localeAwareCompare(b.title) < 0;
            });
            break;
        case CustomSort:
            std::stable_sort(list.begin(), list.end(), [this](const ItemData &a, const ItemData &b) {
                return m_order.rank(a.key()) < m_order.rank(b.key());
            });
            break;
        default:
            break;
        }
        const auto rest = std::stable_partition(list.begin(), list.end(),
                                                [](const ItemData &item) { return item.pinned; });
        if (m_sort->currentIndex() != CustomSort)
            std::stable_partition(rest, list.end(), [](const ItemData &item) {
                return item.kind != QLatin1String("downloaded") && item.kind != QLatin1String("podcasts");
            });
    };
    sortItems(topLevel);

    QVector<ItemData> result;
    for (const ItemData &item : std::as_const(topLevel)) {
        result.append(item);
        if (item.kind != QLatin1String("local-folder"))
            continue;
        QVector<ItemData> children = folderChildren.value(item.folderId);
        sortItems(children);
        result += children;
    }
    return result;
}

void LibrarySidebar::onRowMoved(int row)
{
    const QString key = m_list->item(row)->data(KeyRole).toString();
    const QString previousKey = row > 0 ? m_list->item(row - 1)->data(KeyRole).toString() : QString();
    QStringList shown;
    for (const ItemData &item : arranged(pinnedItems()))
        shown.append(item.key());
    m_order.move(shown, key, previousKey);

    // After the drop has finished: the view still holds the moved row.
    QTimer::singleShot(0, this, [this] {
        if (m_sort->currentIndex() != CustomSort) {
            const QSignalBlocker blocker(m_sort);
            m_sort->setCurrentIndex(CustomSort);
            QSettings().setValue(kSortKey, int(CustomSort));
        }
        rebuildListInPlace();
    });
}

void LibrarySidebar::rebuildListInPlace()
{
    const int scroll = m_list->verticalScrollBar()->value();
    rebuildList();
    m_list->doItemsLayout();
    m_list->verticalScrollBar()->setValue(scroll);
}
