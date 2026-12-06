#include "LibrarySidebar.h"

#include "ArtworkCache.h"
#include "LocalLibrary.h"
#include "ModalDialog.h"
#include "PlayerController.h"
#include "YtDlp.h"

#include "Theme.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPropertyAnimation>
#include <QScreen>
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
    RemoteIdRole,
    FolderIdRole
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

        const int folderIndent = index.data(FolderIdRole).toInt() > 0 ? 18 : 0;
        const QRect cover(pill.left() + 8 + folderIndent, row.center().y() - 18, 36, 36);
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

// One option row in the create popover: frosted icon badge, bold title,
// muted subtitle, optional badge pill (e.g. "Beta").
class CreateMenuRow : public QWidget
{
public:
    CreateMenuRow(const QString &iconName, const QColor &iconColor, const QString &title,
                  const QString &subtitle, const QString &badge, QWidget *parent)
        : QWidget(parent)
        , m_title(title)
        , m_subtitle(subtitle)
        , m_badge(badge)
    {
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
        setFixedHeight(subtitle.isEmpty() ? 56 : 64);
        setAccessibleName(title);
        m_icon = Theme::iconPixmap(iconName, iconColor, 20);
    }

    std::function<void()> onActivated;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        if (m_hover) {
            QPainterPath path;
            path.addRoundedRect(QRectF(rect()).adjusted(6, 2, -6, -2), 12, 12);
            painter.fillPath(path, QColor(255, 255, 255, 20));
        }

        const QRect badgeRect(18, height() / 2 - 19, 38, 38);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 16));
        painter.drawEllipse(badgeRect);
        painter.drawPixmap(badgeRect.center() - QPoint(m_icon.width() / 2, m_icon.height() / 2),
                           m_icon);

        const int textX = badgeRect.right() + 14;
        const int textW = width() - textX - 14;
        const int titleY = m_subtitle.isEmpty() ? height() / 2 - 9 : height() / 2 - 17;

        const QFont titleFont = Theme::font(14, QFont::DemiBold);
        painter.setFont(titleFont);
        painter.setPen(Theme::text());
        const int badgeReserve = m_badge.isEmpty() ? 0 : 64;
        const QString shownTitle = QFontMetrics(titleFont).elidedText(
            m_title, Qt::ElideRight, qMax(10, textW - badgeReserve));
        const int titleAdvance = QFontMetrics(titleFont).horizontalAdvance(shownTitle);
        painter.drawText(QRect(textX, titleY, textW, 18), Qt::AlignLeft | Qt::AlignVCenter,
                         shownTitle);

        if (!m_badge.isEmpty()) {
            painter.setFont(Theme::font(10, QFont::Bold));
            const int badgeW = QFontMetrics(painter.font()).horizontalAdvance(m_badge) + 16;
            const QRect badge(textX + titleAdvance + 8, titleY + 1, badgeW, 18);
            if (badge.right() <= width() - 12) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(QStringLiteral("#1ED760")));
                painter.drawRoundedRect(badge, 9, 9);
                painter.setPen(Qt::white);
                painter.drawText(badge, Qt::AlignCenter, m_badge);
            }
        }

        if (!m_subtitle.isEmpty()) {
            painter.setFont(Theme::font(12));
            painter.setPen(Theme::muted());
            painter.drawText(QRect(textX, height() / 2 + 3, textW, 16),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             painter.fontMetrics().elidedText(m_subtitle, Qt::ElideRight, textW));
        }
    }

    void enterEvent(QEnterEvent *event) override
    {
        m_hover = true;
        update();
        QWidget::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hover = false;
        update();
        QWidget::leaveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            const QPointer<CreateMenuRow> self(this);
            if (onActivated)
                onActivated();
            if (!self)
                return;
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    QPixmap m_icon;
    QString m_title;
    QString m_subtitle;
    QString m_badge;
    bool m_hover = false;
};

// Spotify-style "Create" popover: frosted dark card with header
// (✕ Create ⤢) and option rows,.fade-in on show, Popup flag so it
// dismisses on outside click/Esc like a system menu.
class CreateMenuPopover : public QWidget
{
public:
    explicit CreateMenuPopover(QWidget *parent = nullptr) : QWidget(parent)
    {
        setWindowFlag(Qt::Popup);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        setObjectName(QStringLiteral("CreateMenuPopover"));

        m_layout = new QVBoxLayout(this);
        m_layout->setContentsMargins(10, 10, 10, 10);
        m_layout->setSpacing(2);

        auto *header = new QWidget(this);
        header->setFixedHeight(40);
        auto *headerLayout = new QHBoxLayout(header);
        headerLayout->setContentsMargins(4, 2, 4, 6);
        headerLayout->setSpacing(4);
        auto *closeBtn = new QToolButton(header);
        closeBtn->setObjectName(QStringLiteral("IconButton"));
        closeBtn->setIcon(Theme::icon(QStringLiteral("close"), Theme::muted(), 16));
        closeBtn->setFixedSize(28, 28);
        closeBtn->setCursor(Qt::PointingHandCursor);
        connect(closeBtn, &QToolButton::clicked, this, &QWidget::close);
        auto *title = new QLabel(QStringLiteral("Create"), header);
        title->setFont(Theme::font(15, QFont::DemiBold));
        auto *expandBtn = new QToolButton(header);
        expandBtn->setObjectName(QStringLiteral("IconButton"));
        expandBtn->setIcon(Theme::icon(QStringLiteral("maximize"), Theme::muted(), 14));
        expandBtn->setFixedSize(28, 28);
        expandBtn->setCursor(Qt::PointingHandCursor);
        expandBtn->setToolTip(QStringLiteral("Create playlist"));
        connect(expandBtn, &QToolButton::clicked, this, [this] {
            if (onExpand)
                onExpand();
        });
        headerLayout->addWidget(closeBtn);
        headerLayout->addWidget(title);
        headerLayout->addStretch(1);
        headerLayout->addWidget(expandBtn);
        m_layout->addWidget(header);

        m_fade = new QGraphicsOpacityEffect(this);
        m_fade->setOpacity(1.0);
        setGraphicsEffect(m_fade);
        m_fadeAnim = new QPropertyAnimation(m_fade, "opacity", this);
        m_fadeAnim->setDuration(160);
        m_fadeAnim->setStartValue(0.0);
        m_fadeAnim->setEndValue(1.0);
        m_fadeAnim->setEasingCurve(QEasingCurve::OutCubic);
    }

    std::function<void()> onExpand;

    void addRow(CreateMenuRow *row) { m_layout->addWidget(row); }

    void addDivider()
    {
        auto *divider = new QFrame(this);
        divider->setObjectName(QStringLiteral("CreateMenuDivider"));
        divider->setFixedHeight(1);
        m_layout->addWidget(divider);
    }

    // Trailing stretch absorbs surplus height so fixed-height rows keep
    // their natural pitch instead of extra space being spread between them.
    void addStretchAtEnd() { m_layout->addStretch(1); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!isVisible())
            return;
        QPainter painter(this);
        if (!painter.isActive())
            return;
        painter.setRenderHint(QPainter::Antialiasing);
        QLinearGradient glass(QPointF(0, 0), QPointF(0, height()));
        glass.setColorAt(0.0, QColor(52, 52, 66, 242));
        glass.setColorAt(1.0, QColor(28, 28, 38, 242));
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 16, 16);
        painter.fillPath(path, glass);
        painter.setPen(QColor(255, 255, 255, 44));
        painter.drawPath(path);
    }

    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        if (m_fade && m_fadeAnim) {
            m_fadeAnim->stop();
            m_fade->setOpacity(0.0);
            m_fadeAnim->start();
        }
    }

private:
    QVBoxLayout *m_layout = nullptr;
    QGraphicsOpacityEffect *m_fade = nullptr;
    QPropertyAnimation *m_fadeAnim = nullptr;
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
    connect(createButton, &QPushButton::clicked, this, [this, createButton] {
        showCreateMenu(createButton);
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
    connect(railAdd, &QToolButton::clicked, this, [this, railAdd] {
        showCreateMenu(railAdd);
    });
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
    connect(LocalLibrary::instance(), &LocalLibrary::libraryChanged, this,
            &LibrarySidebar::reloadLocalPlaylists);

    // Prompted-playlist generation completes asynchronously via yt-dlp
    // search results (guarded by m_pendingPromptedId).
    connect(Backend::instance()->ytdlp(), &YtDlp::searchFinished, this,
            [this](const QVector<Track> &tracks) {
                if (m_pendingPromptedId < 0)
                    return;
                const int playlistId = m_pendingPromptedId;
                m_pendingPromptedId = -1;
                int added = 0;
                for (const Track &track : tracks) {
                    if (added >= 10)
                        break;
                    if (LocalLibrary::instance()->addTrack(playlistId, track))
                        ++added;
                }
                emit openLocalPlaylistRequested(playlistId);
            });
    connect(Backend::instance()->ytdlp(), &YtDlp::searchFailed, this,
            [this](const QString &error) {
                if (m_pendingPromptedId < 0)
                    return;
                m_pendingPromptedId = -1;
                ModalDialog::inform(this, QStringLiteral("Prompted Playlist"),
                                    QStringLiteral("Search failed: %1").arg(error));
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

void LibrarySidebar::reloadLocalPlaylists()
{
    removeSavedItemsOfKind(QStringLiteral("local-playlist"));
    removeSavedItemsOfKind(QStringLiteral("local-folder"));

    const QVector<LocalPlaylist> playlists = LocalLibrary::instance()->playlists();
    const auto appendPlaylist = [this](const LocalPlaylist &playlist) {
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
        item.folderId = playlist.folderId;
        m_items.append(item);
        if (!playlist.firstArtworkUrl.isEmpty())
            ArtworkCache::instance()->requestArtwork(item.coverKey,
                                                     playlist.firstArtworkUrl);
    };

    // Folders first (each followed by its playlists), then unfiled ones.
    for (const LocalFolder &folder : LocalLibrary::instance()->folders()) {
        const uint seed = uint(qHash(folder.name));
        ItemData folderItem;
        folderItem.title = folder.name;
        folderItem.subtitle = folder.playlistCount == 1
            ? QStringLiteral("Folder • 1 playlist")
            : QStringLiteral("Folder • %1 playlists").arg(folder.playlistCount);
        folderItem.coverKey = folder.name;
        folderItem.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        folderItem.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        folderItem.kind = QStringLiteral("local-folder");
        folderItem.remoteId = QString::number(folder.id);
        folderItem.folderId = folder.id;
        m_items.append(folderItem);

        for (const LocalPlaylist &playlist : playlists) {
            if (playlist.folderId == folder.id)
                appendPlaylist(playlist);
        }
    }
    for (const LocalPlaylist &playlist : playlists) {
        if (playlist.folderId == 0)
            appendPlaylist(playlist);
    }
    rebuildList();
}

void LibrarySidebar::createLocalPlaylist()
{
    bool ok = false;
    const QString name = ModalDialog::getText(this, QStringLiteral("Create playlist"),
                                              QStringLiteral("Playlist name"),
                                              QStringLiteral("My Playlist"),
                                              QStringLiteral("Create"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;

    const int id = LocalLibrary::instance()->createPlaylist(name);
    if (id > 0) {
        emit openLocalPlaylistRequested(id);
    } else {
        ModalDialog::inform(this, QStringLiteral("Create playlist"),
                            QStringLiteral("Could not create the playlist "
                                           "(local database unavailable)."));
    }
}

void LibrarySidebar::setChartTracks(const QList<moodify::ChartTrack> &tracks)
{
    m_chartTracks = tracks;
}

void LibrarySidebar::createPromptedPlaylist()
{
    if (m_pendingPromptedId >= 0) {
        ModalDialog::inform(this, QStringLiteral("Prompted Playlist"),
                            QStringLiteral("A playlist is already being generated."));
        return;
    }

    bool ok = false;
    const QString prompt = ModalDialog::getText(
                                 this, QStringLiteral("Prompted Playlist"),
                                 QStringLiteral("Describe your playlist — we'll find songs that match"),
                                 QString(), QStringLiteral("Generate"), &ok)
                               .trimmed();
    if (!ok || prompt.isEmpty())
        return;

    QString name = prompt;
    if (name.size() > 48)
        name = name.left(47) + QStringLiteral("…");
    const int id = LocalLibrary::instance()->createPlaylist(name);
    if (id < 0) {
        ModalDialog::inform(this, QStringLiteral("Prompted Playlist"),
                            QStringLiteral("Could not create the playlist "
                                           "(local database unavailable)."));
        return;
    }
    m_pendingPromptedId = id;
    Backend::instance()->ytdlp()->search(prompt, 12);
}

void LibrarySidebar::createBlendPlaylist()
{
    QVector<Track> pool;
    QSet<QString> seen;
    const auto addToPool = [&pool, &seen](Track track) {
        const QString key = track.title.toLower() + QLatin1Char('|')
            + track.artist.toLower();
        if (seen.contains(key))
            return;
        seen.insert(key);
        ensureDisplayData(track);
        pool.append(track);
    };

    const QVector<Track> history = PlayerController::instance()->playHistory();
    for (int i = 0; i < 15 && pool.size() < 25; ++i) {
        if (i < history.size())
            addToPool(history.at(i));
        if (i < m_chartTracks.size() && pool.size() < 25) {
            const moodify::ChartTrack &chart = m_chartTracks.at(i);
            Track track;
            track.title = chart.title;
            track.artist = chart.artist;
            track.artworkUrl = chart.artworkUrl;
            track.coverKey = QStringLiteral("chart:#%1  %2%3")
                                 .arg(chart.rank)
                                 .arg(chart.title,
                                      chart.artist.isEmpty()
                                          ? QString()
                                          : QStringLiteral(" - ") + chart.artist);
            addToPool(track);
        }
    }

    if (pool.isEmpty()) {
        ModalDialog::inform(
            this, QStringLiteral("Blend"),
            QStringLiteral("Play some songs first — your blend needs listening "
                           "history or chart data."));
        return;
    }

    const int id = LocalLibrary::instance()->createPlaylist(QStringLiteral("Blend"));
    if (id < 0) {
        ModalDialog::inform(this, QStringLiteral("Blend"),
                            QStringLiteral("Could not create the playlist "
                                           "(local database unavailable)."));
        return;
    }
    for (const Track &track : pool)
        LocalLibrary::instance()->addTrack(id, track);
    emit openLocalPlaylistRequested(id);
}

void LibrarySidebar::createFolder()
{
    bool ok = false;
    const QString name = ModalDialog::getText(this, QStringLiteral("New folder"),
                                              QStringLiteral("Folder name"), QString(),
                                              QStringLiteral("Create"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;

    const int id = LocalLibrary::instance()->createFolder(name);
    if (id > 0)
        m_expandedFolders.insert(id);
}

void LibrarySidebar::showCreateMenu(QWidget *anchor)
{
    if (!anchor)
        return;

    auto *popover = new CreateMenuPopover(this);
    popover->setFixedWidth(360);

    const auto wrap = [popover](const std::function<void()> &action) {
        return std::function<void()>([popover, action] {
            popover->close();
            if (action)
                action();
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

    addRow(QStringLiteral("music"), QColor(QStringLiteral("#1ED760")),
           QStringLiteral("Playlist"), QStringLiteral("Create a playlist with songs or episodes"),
           QString(), [this] { createLocalPlaylist(); });
    addRow(QStringLiteral("sparkles"), Theme::text(), QStringLiteral("Prompted Playlist"),
           QStringLiteral("Generate a playlist that curates and updates"), QStringLiteral("Beta"),
           [this] { createPromptedPlaylist(); });
    addRow(QStringLiteral("friends"), Theme::text(), QStringLiteral("Blend"),
           QStringLiteral("Combine your top tracks with what's trending"), QString(),
           [this] { createBlendPlaylist(); });
    popover->addDivider();
    addRow(QStringLiteral("folder"), Theme::text(), QStringLiteral("Folder"),
           QStringLiteral("Organize your playlists"), QString(),
           [this] { createFolder(); });
    popover->addStretchAtEnd();

    // Measure the laid-out geometry at a generous height (surplus goes to
    // the trailing stretch), then fix the popover to the Folder row's
    // bottom edge. The last layout item is the stretch spacer, so the
    // Folder row is count()-2.
    popover->resize(360, 480);
    popover->layout()->activate();
    const QLayoutItem *lastRow =
        popover->layout()->itemAt(popover->layout()->count() - 2);
    const int popoverHeight = lastRow->geometry().bottom() + 1
        + popover->layout()->contentsMargins().bottom() + 4;
    popover->setFixedSize(360, popoverHeight);

    QPoint pos = anchor->mapToGlobal(QPoint(0, anchor->height() + 8));
    if (QScreen *screen = QGuiApplication::screenAt(pos)) {
        const QRect avail = screen->availableGeometry();
        pos.setX(qBound(avail.left() + 4, pos.x(), avail.right() - popover->width() - 4));
        if (pos.y() + popover->height() > avail.bottom())
            pos.setY(qMax(avail.top() + 4,
                          anchor->mapToGlobal(QPoint(0, 0)).y() - popover->height() - 8));
    }
    popover->move(pos);
    popover->show();
    popover->raise();
}

void LibrarySidebar::contextMenuEvent(QContextMenuEvent *event)
{
    QListWidgetItem *item = nullptr;
    if (m_list)
        item = m_list->itemAt(m_list->viewport()->mapFrom(this, event->pos()));

    if (item && item->data(KindRole) == QLatin1String("local-folder")) {
        const int folderId = item->data(FolderIdRole).toInt();
        const QString title = item->data(TitleRole).toString();
        const bool expanded = m_expandedFolders.contains(folderId);

        QMenu menu(this);
        QAction *toggleAction = menu.addAction(expanded ? QStringLiteral("Collapse folder")
                                                         : QStringLiteral("Expand folder"));
        QAction *renameAction = menu.addAction(QStringLiteral("Rename…"));
        menu.addSeparator();
        QAction *deleteAction = menu.addAction(QStringLiteral("Delete folder"));

        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == toggleAction) {
            if (expanded)
                m_expandedFolders.remove(folderId);
            else
                m_expandedFolders.insert(folderId);
            rebuildList();
        } else if (chosen == renameAction) {
            bool ok = false;
            const QString name = ModalDialog::getText(
                this, QStringLiteral("Rename folder"), QStringLiteral("Folder name"), title,
                QStringLiteral("Rename"), &ok);
            if (ok)
                LocalLibrary::instance()->renameFolder(folderId, name);
        } else if (chosen == deleteAction) {
            if (ModalDialog::confirm(
                    this, QStringLiteral("Delete folder"),
                    QStringLiteral("Delete \"%1\"? Playlists inside it will move out.")
                        .arg(title),
                    QStringLiteral("Delete"), true)) {
                m_expandedFolders.remove(folderId);
                LocalLibrary::instance()->deleteFolder(folderId);
            }
        }
        event->accept();
        return;
    }

    if (item && item->data(KindRole) == QLatin1String("local-playlist")) {
        const int playlistId = item->data(RemoteIdRole).toString().toInt();
        const QString title = item->data(TitleRole).toString();

        QMenu menu(this);
        QAction *openAction = menu.addAction(QStringLiteral("Open"));
        QAction *renameAction = menu.addAction(QStringLiteral("Rename…"));

        QMenu *moveMenu = menu.addMenu(QStringLiteral("Move to folder"));
        QAction *noneAction = moveMenu->addAction(QStringLiteral("None"));
        connect(noneAction, &QAction::triggered, this, [this, playlistId] {
            LocalLibrary::instance()->setPlaylistFolder(playlistId, 0);
        });
        for (const LocalFolder &folder : LocalLibrary::instance()->folders()) {
            QAction *folderAction = moveMenu->addAction(folder.name);
            connect(folderAction, &QAction::triggered, this,
                    [this, playlistId, folderId = folder.id] {
                        m_expandedFolders.insert(folderId);
                        LocalLibrary::instance()->setPlaylistFolder(playlistId, folderId);
                    });
        }

        menu.addSeparator();
        QAction *deleteAction = menu.addAction(QStringLiteral("Delete playlist"));

        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == openAction) {
            emit openLocalPlaylistRequested(playlistId);
        } else if (chosen == renameAction) {
            bool ok = false;
            const QString name = ModalDialog::getText(
                this, QStringLiteral("Rename playlist"), QStringLiteral("Playlist name"),
                title, QStringLiteral("Rename"), &ok);
            if (ok)
                LocalLibrary::instance()->renamePlaylist(playlistId, name);
        } else if (chosen == deleteAction) {
            if (ModalDialog::confirm(
                    this, QStringLiteral("Delete playlist"),
                    QStringLiteral("Delete \"%1\"? This cannot be undone.").arg(title),
                    QStringLiteral("Delete"), true))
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
              << QStringLiteral("saved-playlist") << QStringLiteral("local-playlist")
              << QStringLiteral("local-folder");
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
        if (item.kind == QLatin1String("local-playlist") && item.folderId > 0
            && search.isEmpty() && !m_expandedFolders.contains(item.folderId))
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
        listItem->setData(FolderIdRole, item.folderId);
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
