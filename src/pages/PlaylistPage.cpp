#include "PlaylistPage.h"

#include "ArtworkCache.h"
#include "CoverWidget.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SavedLibrary.h"
#include "Theme.h"
#include "TrackMenu.h"
#include "TrackTableView.h"

#include <QButtonGroup>
#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>


using namespace moodify;
namespace {

QString totalDuration(const QVector<Track> &tracks)
{
    int seconds = 0;
    for (const Track &track : tracks)
        seconds += track.durationSec;
    if (seconds >= 3600)
        return QStringLiteral("%1 hr %2 min").arg(seconds / 3600).arg((seconds % 3600) / 60);
    return QStringLiteral("%1 min").arg(seconds / 60);
}

QColor mixColor(const QColor &a, const QColor &b, qreal t)
{
    return QColor(int(a.red() + (b.red() - a.red()) * t),
                  int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t));
}

class PlaylistHeader : public QWidget
{
public:
    PlaylistHeader(const QString &badge, const QString &title, const QString &description,
                   const QString &meta, const QColor &color1, const QColor &color2,
                   const QString &coverKey, QWidget *parent)
        : QWidget(parent)
        , m_color1(color1)
        , m_color2(color2)
        , m_coverKey(coverKey)
    {
        setFixedHeight(286);



        connect(ArtworkCache::instance(), &ArtworkCache::artworkReady, this,
                [this](const QString &key) {
                    if (key == m_coverKey) {
                        m_blurredCover = QPixmap();
                        update();
                    }
                });

        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(24, 24, 24, 20);
        layout->setSpacing(22);

        auto *cover = new CoverWidget(this);
        cover->setFixedSize(190, 190);
        cover->setCornerRadius(8);
        cover->setCover(coverKey, color1, color2);
        layout->addWidget(cover, 0, Qt::AlignBottom);

        auto *text = new QVBoxLayout;
        text->setContentsMargins(0, 0, 0, 0);
        text->setSpacing(8);
        text->addStretch(1);

        auto *badgeLabel = new QLabel(badge.toUpper(), this);
        badgeLabel->setFont(Theme::font(11, QFont::Bold));
        text->addWidget(badgeLabel);

        auto *titleLabel = new QLabel(title, this);
        titleLabel->setFont(Theme::font(34, QFont::Black));
        titleLabel->setWordWrap(true);
        text->addWidget(titleLabel);

        if (!description.isEmpty()) {
            auto *descriptionLabel = new QLabel(description, this);
            descriptionLabel->setObjectName(QStringLiteral("MutedLabel"));
            descriptionLabel->setFont(Theme::font(13));
            descriptionLabel->setWordWrap(true);
            descriptionLabel->setMaximumWidth(720);
            text->addWidget(descriptionLabel);
        }

        m_metaLabel = new QLabel(meta, this);
        m_metaLabel->setFont(Theme::font(12));
        text->addWidget(m_metaLabel);
        text->addStretch(1);
        layout->addLayout(text, 1);
    }

    void setMetaText(const QString &text)
    {
        if (m_metaLabel)
            m_metaLabel->setText(text);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);




        if (m_blurredCover.isNull() || m_blurredForSize != size()) {
            const QPixmap cover = Theme::cover(m_coverKey, m_color1, m_color2, 256);
            QPixmap small = cover.scaledToWidth(48, Qt::SmoothTransformation);
            small = small.scaledToWidth(12, Qt::SmoothTransformation);
            m_blurredCover = small.scaled(size(), Qt::KeepAspectRatioByExpanding,
                                          Qt::SmoothTransformation);
            m_blurredForSize = size();
        }
        if (!m_blurredCover.isNull())
            painter.drawPixmap(rect(), m_blurredCover);

        QLinearGradient gradient(0, 0, width(), height());
        QColor top = m_color1.lighter(108);
        top.setAlpha(150);
        gradient.setColorAt(0.0, top);
        QColor mid = mixColor(m_color1, QColor("#14141C"), 0.68);
        mid.setAlpha(168);
        gradient.setColorAt(0.55, mid);
        QColor bottom("#14141C");
        bottom.setAlpha(242);
        gradient.setColorAt(1.0, bottom);
        painter.fillRect(rect(), gradient);

        QRadialGradient glow(QPointF(width() * 0.22, height() * 0.2), width() * 0.55);
        glow.setColorAt(0.0, QColor(m_color2.red(), m_color2.green(), m_color2.blue(), 70));
        glow.setColorAt(1.0, QColor(0, 0, 0, 0));
        painter.fillRect(rect(), glow);
    }

private:
    QColor m_color1;
    QColor m_color2;
    QLabel *m_metaLabel = nullptr;
    QString m_coverKey;
    QPixmap m_blurredCover;
    QSize m_blurredForSize;
};

}

PlaylistPage::PlaylistPage(const PlaylistInfo &playlist, QWidget *parent)
    : QWidget(parent)
{
    m_libraryKind = QStringLiteral("local");
    m_libraryId = QString::number(playlist.id);
    m_libraryTitle = playlist.title;
    const QString creator = playlist.creator;
    setup(QStringLiteral("Public Playlist"), playlist.title, playlist.description,
          [creator](int count, const QString &duration) {
              return QStringLiteral("%1 • %2 songs, %3").arg(creator).arg(count).arg(duration);
          },
          playlist.color1, playlist.color2, playlist.title, playlist.tracks);
}

PlaylistPage::PlaylistPage(const AlbumInfo &album, QWidget *parent)
    : QWidget(parent)
{
    m_libraryKind = QStringLiteral("album");
    m_libraryTitle = album.title;
    m_libraryArtist = album.artist;
    const QString artist = album.artist;
    const int year = album.year;
    setup(QStringLiteral("Album"), album.title,
          QStringLiteral("Listen to %1 by %2.").arg(album.title, album.artist),
          [artist, year](int count, const QString &duration) {
              return QStringLiteral("%1 • %2 • %3 songs, %4")
                  .arg(artist)
                  .arg(year)
                  .arg(count)
                  .arg(duration);
          },
          album.color1, album.color2, album.title, album.tracks);
}

void PlaylistPage::setTracks(const QVector<Track> &tracks)
{
    m_tracks = tracks;
    for (const Track &track : tracks)
        ArtworkCache::instance()->requestArtwork(track);
    if (m_table)
        m_table->setTracks(m_tracks);
    if (m_header && m_metaFormatter) {


        static_cast<PlaylistHeader *>(m_header)
            ->setMetaText(m_metaFormatter(m_tracks.size(), totalDuration(m_tracks)));
    }
}

void PlaylistPage::setLibraryKey(const QString &kind, const QString &id, const QString &title,
                                 const QString &artist)
{
    m_libraryKind = kind;
    m_libraryId = id;
    m_libraryTitle = title;
    m_libraryArtist = artist;
    refreshSaveButton();
}

bool PlaylistPage::isSavedToLibrary() const
{
    if (m_libraryKind == QLatin1String("album"))
        return SavedLibrary::instance()->isAlbumSaved(m_libraryTitle, m_libraryArtist);
    if (m_libraryKind.isEmpty())
        return m_saveButton && m_saveButton->isChecked();
    return SavedLibrary::instance()->isPlaylistSaved(m_libraryKind, m_libraryId, m_libraryTitle);
}

void PlaylistPage::refreshSaveButton()
{
    if (!m_saveButton)
        return;
    const QSignalBlocker blocker(m_saveButton);
    const bool saved = isSavedToLibrary();
    m_saveButton->setChecked(saved);
    m_saveButton->setText(saved ? QStringLiteral("Saved") : QStringLiteral("Save"));
    m_saveButton->setIcon(saved ? Theme::icon(QStringLiteral("check"), Theme::green(), 14)
                                : QIcon());
    m_saveButton->setToolTip(m_libraryKind.isEmpty()
                                 ? QStringLiteral("Save")
                                 : saved ? QStringLiteral("Remove from Your Library")
                                         : QStringLiteral("Add to Your Library"));
}

void PlaylistPage::toggleLibrarySave()
{
    if (m_libraryKind.isEmpty()) {
        if (m_saveButton)
            m_saveButton->setChecked(!m_saveButton->isChecked());
        refreshSaveButton();
        return;
    }
    const bool nowSaved = !isSavedToLibrary();
    if (m_libraryKind == QLatin1String("album")) {
        SavedLibrary::instance()->setAlbumSaved(m_libraryTitle, m_libraryArtist, nowSaved);
    } else {
        SavedLibrary::instance()->setPlaylistSaved(m_libraryKind, m_libraryId,
                                                   m_libraryTitle, nowSaved);
    }
    refreshSaveButton();
}

void PlaylistPage::setup(const QString &badge, const QString &title, const QString &description,
                         const std::function<QString(int, const QString &)> &metaFormatter,
                         const QColor &color1, const QColor &color2,
                         const QString &coverKey, const QVector<Track> &tracks)
{
    m_metaFormatter = metaFormatter;
    m_tracks = tracks;
    for (const Track &track : tracks)
        ArtworkCache::instance()->requestArtwork(track);
    if (!tracks.isEmpty())
        ArtworkCache::instance()->requestArtwork(coverKey, tracks.first().artworkUrl);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_header = new PlaylistHeader(badge, title, description,
                                  metaFormatter(tracks.size(), totalDuration(tracks)),
                                  color1, color2, coverKey, this);
    root->addWidget(m_header);

    auto *toolbar = new QWidget(this);
    auto *toolbarLayout = new QHBoxLayout(toolbar);
    toolbarLayout->setContentsMargins(24, 10, 24, 10);
    toolbarLayout->setSpacing(12);

    auto *playButton = new QPushButton(QStringLiteral("Play"), toolbar);
    playButton->setObjectName(QStringLiteral("GreenPill"));
    playButton->setIcon(Theme::icon(QStringLiteral("play"), Qt::black, 16));
    playButton->setIconSize(QSize(16, 16));
    playButton->setCursor(Qt::PointingHandCursor);
    playButton->setFixedHeight(44);

    auto *shuffleButton = new QToolButton(toolbar);
    shuffleButton->setObjectName(QStringLiteral("IconButton"));
    shuffleButton->setIcon(Theme::icon(QStringLiteral("shuffle"), Theme::muted(), 20));
    shuffleButton->setToolTip(QStringLiteral("Shuffle play"));
    shuffleButton->setCursor(Qt::PointingHandCursor);
    shuffleButton->setFixedSize(40, 40);

    auto *saveButton = new QPushButton(QStringLiteral("Save"), toolbar);
    saveButton->setObjectName(QStringLiteral("OutlinePill"));
    saveButton->setCheckable(true);
    saveButton->setCursor(Qt::PointingHandCursor);

    auto *moreButton = new QToolButton(toolbar);
    moreButton->setObjectName(QStringLiteral("IconButton"));
    moreButton->setIcon(Theme::icon(QStringLiteral("more"), Theme::muted(), 20));
    moreButton->setToolTip(QStringLiteral("More options"));

    auto *viewFrame = new QFrame(toolbar);
    viewFrame->setObjectName(QStringLiteral("Segmented"));
    viewFrame->setFixedHeight(34);
    auto *viewLayout = new QHBoxLayout(viewFrame);
    viewLayout->setContentsMargins(3, 3, 3, 3);
    viewLayout->setSpacing(0);
    auto *listButton = new QPushButton(QStringLiteral("List"), viewFrame);
    listButton->setObjectName(QStringLiteral("Segment"));
    listButton->setCheckable(true);
    listButton->setChecked(true);
    auto *compactButton = new QPushButton(QStringLiteral("Compact"), viewFrame);
    compactButton->setObjectName(QStringLiteral("Segment"));
    compactButton->setCheckable(true);
    auto *viewGroup = new QButtonGroup(this);
    viewGroup->setExclusive(true);
    viewGroup->addButton(listButton);
    viewGroup->addButton(compactButton);
    viewLayout->addWidget(listButton);
    viewLayout->addWidget(compactButton);

    toolbarLayout->addWidget(playButton);
    toolbarLayout->addWidget(shuffleButton);
    toolbarLayout->addWidget(saveButton);
    toolbarLayout->addWidget(moreButton);
    toolbarLayout->addStretch(1);
    toolbarLayout->addWidget(viewFrame);
    root->addWidget(toolbar);

    m_table = new TrackTableView(this);
    m_table->setTracks(m_tracks);
    root->addWidget(m_table, 1);

    PlayerController *player = PlayerController::instance();
    connect(playButton, &QPushButton::clicked, this, [this] {
        if (!m_tracks.isEmpty())
            PlayerController::instance()->playTrack(m_tracks.first(), m_tracks);
    });
    connect(shuffleButton, &QToolButton::clicked, this, [this] {
        if (m_tracks.isEmpty())
            return;
        PlayerController *controller = PlayerController::instance();
        if (!controller->shuffleEnabled())
            controller->toggleShuffle();
        const int index = QRandomGenerator::global()->bounded(m_tracks.size());
        controller->playTrack(m_tracks.at(index), m_tracks);
    });
    m_saveButton = saveButton;
    connect(saveButton, &QPushButton::clicked, this, [this] { toggleLibrarySave(); });
    connect(SavedLibrary::instance(), &SavedLibrary::libraryChanged, this,
            [this] { refreshSaveButton(); });
    refreshSaveButton();
    connect(m_table, &TrackTableView::trackActivated, this, [this](const Track &track) {
        PlayerController::instance()->playTrack(track, m_tracks);
    });
    connect(m_table, &TrackTableView::likeRequested, player, &PlayerController::toggleLike);
    connect(m_table, &TrackTableView::menuRequested, this, [this](const Track &track,
                                                                 const QPoint &position) {
        TrackMenus::show(m_table, track, position, -1, m_localPlaylistId);
    });
    connect(player, &PlayerController::likedSongsChanged, m_table->viewport(),
            qOverload<>(&QWidget::update));
    connect(listButton, &QPushButton::toggled, this, [this](bool checked) {
        if (checked)
            m_table->setCompact(false);
    });
    connect(compactButton, &QPushButton::toggled, this, [this](bool checked) {
        if (checked)
            m_table->setCompact(true);
    });

    QMenu *menu = new QMenu(moreButton);
    QAction *queueAction = menu->addAction(QStringLiteral("Add to queue"));
    connect(queueAction, &QAction::triggered, this, [this] {
        for (const Track &track : m_tracks)
            PlayerController::instance()->addToQueue(track);
    });
    QAction *likeAction = menu->addAction(QStringLiteral("Save to Liked Songs"));
    connect(likeAction, &QAction::triggered, this, [this] {
        if (!m_tracks.isEmpty())
            PlayerController::instance()->toggleLike(m_tracks.first());
    });
    menu->addSeparator();
    QAction *artistAction = menu->addAction(QStringLiteral("Go to artist"));
    connect(artistAction, &QAction::triggered, this, [this] {
        if (!m_tracks.isEmpty())
            Navigation::instance()->openArtistRequested(m_tracks.first().artist);
    });
    QAction *albumAction = menu->addAction(QStringLiteral("Go to album"));
    connect(albumAction, &QAction::triggered, this, [this] {
        if (!m_tracks.isEmpty())
            Navigation::instance()->openAlbumRequested(m_tracks.first().album);
    });
    QAction *copyAction = menu->addAction(QStringLiteral("Copy link"));
    connect(copyAction, &QAction::triggered, this, [title] {
        QApplication::clipboard()->setText(QStringLiteral("spotify:playlist:%1").arg(title));
    });
    moreButton->setMenu(menu);
    moreButton->setPopupMode(QToolButton::InstantPopup);
}
