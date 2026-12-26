#include "PlaylistPage.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Backend.h"
#include "CoverWidget.h"
#include "DownloadManager.h"
#include "PlaylistShare.h"
#include "RadioBuilder.h"
#include "LocalLibrary.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SavedLibrary.h"
#include "SegmentButton.h"
#include "SegmentedTrack.h"
#include "SpotifyDownloader.h"
#include "Theme.h"
#include "TrackMenu.h"
#include "TrackTableView.h"

#include <QButtonGroup>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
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

void setIconOnly(QPushButton *button, bool iconOnly)
{
    button->setProperty("iconOnly", iconOnly);
    button->style()->unpolish(button);
    button->style()->polish(button);
}

void showAsPill(QPushButton *button, const QString &icon, const QString &label)
{
    const int size = button->style()->pixelMetric(QStyle::PM_ButtonIconSize);
    button->setText(label);
    button->setIcon(icon.isEmpty() ? QIcon() : Theme::icon(icon, Theme::green(), 14));
    button->setIconSize(QSize(size, size));
    setIconOnly(button, false);
}

// The Minimal toolbar: the label moves to the accessible name, and green
// marks an action that is on.
void showAsIcon(QPushButton *button, const QString &icon, const QString &label, bool on)
{
    button->setText(QString());
    button->setAccessibleName(label);
    button->setIcon(Theme::icon(icon, on ? Theme::green() : Theme::muted(), 20));
    button->setIconSize(QSize(20, 20));
    setIconOnly(button, true);
}

class PlaylistHeader : public QWidget
{
public:
    PlaylistHeader(moodify::AppContext &context, const QString &badge, const QString &title,
                   const QString &description, const QString &meta, const QColor &color1,
                   const QColor &color2, const QString &coverKey, QWidget *parent)
        : QWidget(parent)
        , m_context(context)
        , m_color1(color1)
        , m_color2(color2)
        , m_coverKey(coverKey)
    {
        // Artwork-gradient header: labels stay white (see the PageHeader
        // counter-rules in Theme::styleSheet()).
        setObjectName(QStringLiteral("PageHeader"));
        setFixedHeight(286);



        connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
                [this](const QString &key) {
                    if (key == m_coverKey) {
                        m_blurredCover = QPixmap();
                        update();
                    }
                });

        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(24, 24, 24, 20);
        layout->setSpacing(22);

        auto *cover = new CoverWidget(m_context, this);
        cover->setFixedSize(190, 190);
        cover->setCornerRadius(16);
        cover->setCover(coverKey, color1, color2);
        layout->addWidget(cover, 0, Qt::AlignBottom);

        auto *text = new QVBoxLayout;
        text->setContentsMargins(0, 0, 0, 0);
        text->setSpacing(8);
        text->addStretch(1);

        auto *badgeLabel = new QLabel(badge.toUpper(), this);
        badgeLabel->setFont(Theme::font(11, QFont::Bold));
        text->addWidget(badgeLabel);

        // Title row: label + inline editor (hidden until rename) + pencil.
        auto *titleRow = new QHBoxLayout;
        titleRow->setContentsMargins(0, 0, 0, 0);
        titleRow->setSpacing(8);

        m_titleLabel = new QLabel(title, this);
        m_titleLabel->setObjectName(QStringLiteral("PageTitle"));
        m_titleLabel->setFont(Theme::font(34, QFont::Black));
        m_titleLabel->setWordWrap(true);
        m_titleLabel->installEventFilter(this);
        titleRow->addWidget(m_titleLabel);

        m_titleEditor = new QLineEdit(title, this);
        m_titleEditor->setObjectName(QStringLiteral("PageTitle"));
        m_titleEditor->setFont(Theme::font(34, QFont::Black));
        m_titleEditor->setStyleSheet(
            QStringLiteral("QLineEdit { background: transparent; border: none; color: #FFFFFF; }"));
        m_titleEditor->setMinimumWidth(220);
        m_titleEditor->hide();
        m_titleEditor->installEventFilter(this);
        titleRow->addWidget(m_titleEditor, 1);
        connect(m_titleEditor, &QLineEdit::editingFinished, this, [this] { commitEdit(); });

        m_editButton = new QToolButton(this);
        m_editButton->setObjectName(QStringLiteral("IconButton"));
        m_editButton->setIcon(Theme::icon(QStringLiteral("edit"), Qt::white, 18));
        m_editButton->setIconSize(QSize(18, 18));
        m_editButton->setFixedSize(34, 34);
        m_editButton->setCursor(Qt::PointingHandCursor);
        m_editButton->setToolTip(tr("Rename playlist"));
        m_editButton->setAccessibleName(QStringLiteral("Rename playlist"));
        m_editButton->hide();
        connect(m_editButton, &QToolButton::clicked, this, [this] { startEdit(); });
        titleRow->addWidget(m_editButton, 0, Qt::AlignTop);
        text->addLayout(titleRow);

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

    // Inline rename (local playlists only): the pencil button / a
    // double-click on the title swaps the label for an editor; Enter or
    // focus-out commits through onTitleChanged, Esc cancels.
    std::function<void(const QString &)> onTitleChanged;

    void setEditable(bool editable)
    {
        m_editable = editable;
        if (m_editButton)
            m_editButton->setVisible(editable && !m_editing);
    }

    void setTitleText(const QString &text)
    {
        if (m_titleLabel)
            m_titleLabel->setText(text);
    }

    void startEdit()
    {
        if (!m_editable || m_editing || !m_titleEditor)
            return;
        m_editing = true;
        m_editCancelled = false;
        m_titleEditor->setText(m_titleLabel->text());
        m_titleLabel->hide();
        m_editButton->hide();
        m_titleEditor->show();
        m_titleEditor->setFocus();
        m_titleEditor->selectAll();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_titleEditor && event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Escape) {
                m_editCancelled = true;
                commitEdit();
                return true;
            }
        }
        if (watched == m_titleLabel && event->type() == QEvent::MouseButtonDblClick) {
            startEdit();
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (Theme::minimal())
            return; // no header artwork: the sharp cover stands alone
        // The header background is baked into an offscreen pixmap
        // (including the bottom fade) and blended over the card.
        // Baking matters: erasing (DestinationOut) directly on the
        // widget would also erase the card background already painted
        // beneath in the shared backing store, leaving a black band.
        const QColor accentNow = Theme::accent();
        // Quantize the cache-key accent: it derives from artwork pixels,
        // so an exact match rebakes the whole header on any 1-step
        // accent change between tracks.
        const auto quantizedAccent = [](const QColor &c) {
            return QColor(c.red() / 8 * 8, c.green() / 8 * 8, c.blue() / 8 * 8);
        };
        const QColor accentKey = quantizedAccent(accentNow);
        if (!m_headerPixmap.isNull() && m_headerForSize == size()
            && m_headerForAccent == accentKey) {
            QPainter cached(this);
            cached.setRenderHint(QPainter::Antialiasing);
            cached.setRenderHint(QPainter::SmoothPixmapTransform);
            cached.drawPixmap(0, 0, m_headerPixmap);
            return;
        }
        QPixmap pixmap(size());
        pixmap.fill(Qt::transparent);
        {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        // Follow the content card's 24px rounded corners so the artwork
        // doesn't square off over them. The bottom corners are rounded
        // by the same clip but invisible: the fade below erases to
        // transparent well before the bottom edge.
        QPainterPath clipPath;
        clipPath.addRoundedRect(QRectF(rect()), 24, 24);
        painter.setClipPath(clipPath);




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

        // Dynamic tint: blend the artwork colors toward the live dynamic
        // accent (the same color that tints the window backdrop), so the
        // header follows it as tracks change instead of staying fixed;
        // e.g. a playlist's hard-coded green becomes the accent's hue.
        const QColor accent = Theme::accent();
        const QColor base = mixColor(m_color1, accent, 0.65);
        const QColor glowBase = mixColor(m_color2, accent, 0.5);

        QLinearGradient gradient(0, 0, width(), height());
        QColor top = base.lighter(112);
        top.setAlpha(172);
        gradient.setColorAt(0.0, top);
        QColor mid = mixColor(base, QColor("#14141C"), 0.52);
        mid.setAlpha(184);
        gradient.setColorAt(0.55, mid);
        QColor bottom("#14141C");
        bottom.setAlpha(242);
        gradient.setColorAt(1.0, bottom);
        painter.fillRect(rect(), gradient);

        QRadialGradient glow(QPointF(width() * 0.22, height() * 0.2), width() * 0.55);
        glow.setColorAt(0.0, QColor(glowBase.red(), glowBase.green(), glowBase.blue(), 70));
        glow.setColorAt(1.0, QColor(0, 0, 0, 0));
        painter.fillRect(rect(), glow);

        // Seamless bottom fade: erase the artwork toward the bottom so
        // the header melts into the card/toolbar below instead of ending
        // at a hard edge. Child widgets (cover, labels) paint afterwards
        // and stay crisp.
        painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        QLinearGradient fade(0, height() * 0.5, 0, height() * 0.88);
        fade.setColorAt(0.0, QColor(0, 0, 0, 0));
        fade.setColorAt(1.0, QColor(0, 0, 0, 255));
        painter.fillRect(QRectF(0, height() * 0.5, width(), height() * 0.5), fade);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        }
        m_headerPixmap = pixmap;
        m_headerForSize = size();
        m_headerForAccent = accentKey;
        QPainter result(this);
        result.setRenderHint(QPainter::Antialiasing);
        result.setRenderHint(QPainter::SmoothPixmapTransform);
        result.drawPixmap(0, 0, m_headerPixmap);
    }

private:
    void commitEdit()
    {
        if (!m_editing || !m_titleEditor)
            return;
        m_editing = false;
        const QString name = m_editCancelled ? m_titleLabel->text()
                                             : m_titleEditor->text().trimmed();
        m_titleEditor->hide();
        m_titleLabel->show();
        if (m_editable && m_editButton)
            m_editButton->show();
        if (!name.isEmpty() && name != m_titleLabel->text()) {
            m_titleLabel->setText(name);
            if (onTitleChanged)
                onTitleChanged(name);
        }
    }

    moodify::AppContext &m_context;
    QColor m_color1;
    QColor m_color2;
    QLabel *m_metaLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLineEdit *m_titleEditor = nullptr;
    QToolButton *m_editButton = nullptr;
    bool m_editable = false;
    bool m_editing = false;
    bool m_editCancelled = false;
    QString m_coverKey;
    QPixmap m_blurredCover;
    QSize m_blurredForSize;
    QPixmap m_headerPixmap;
    QSize m_headerForSize;
    QColor m_headerForAccent;
};

}

PlaylistPage::PlaylistPage(moodify::AppContext &context, const PlaylistInfo &playlist,
                         QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    m_libraryKind = QStringLiteral("local");
    m_libraryId = QString::number(playlist.id);
    m_libraryTitle = playlist.title;
    const QString creator = playlist.creator;
    const QString coverUrl = playlist.id > 0
        ? m_context.localLibrary.playlistCoverUrl(playlist.id)
        : QString();
    const QString badge = playlist.id > 0        ? QStringLiteral("Local Playlist")
                          : playlist.isPublic ? QStringLiteral("Public Playlist")
                                              : QStringLiteral("Playlist");
    setup(badge, playlist.title, playlist.description,
          [creator](int count, const QString &duration) {
              return QStringLiteral("%1 • %2 songs, %3").arg(creator).arg(count).arg(duration);
          },
          playlist.color1, playlist.color2, coverUrl.isEmpty() ? playlist.title : coverUrl,
          playlist.tracks, coverUrl);
}

PlaylistPage::PlaylistPage(moodify::AppContext &context, const AlbumInfo &album,
                         QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    m_libraryKind = QStringLiteral("album");
    m_libraryTitle = album.title;
    m_libraryArtist = album.artist;
    const QString artist = album.artist;
    const int year = album.year;
    setup(QStringLiteral("Album"), album.title,
          QStringLiteral("Listen to %1 by %2.").arg(album.title, album.artist),
          [artist, year](int count, const QString &duration) {
              if (year <= 0)
                  return QStringLiteral("%1 • %2 songs, %3").arg(artist).arg(count).arg(duration);
              return QStringLiteral("%1 • %2 • %3 songs, %4")
                  .arg(artist)
                  .arg(year)
                  .arg(count)
                  .arg(duration);
          },
          album.color1, album.color2, album.title, album.tracks);
}

void PlaylistPage::setEmptyText(const QString &text)
{
    if (m_emptyLabel)
        m_emptyLabel->setText(text);
}

void PlaylistPage::setLocalPlaylistId(int playlistId)
{
    m_localPlaylistId = playlistId;
    if (playlistId < 0 || !m_header)
        return;
    auto *header = static_cast<PlaylistHeader *>(m_header);
    header->setEditable(true);
    header->onTitleChanged = [this, header](const QString &name) {
        if (m_context.localLibrary.renamePlaylist(m_localPlaylistId, name)) {
            m_libraryTitle = name;
        } else {
            // DB unavailable/failed: revert the optimistic label update.
            header->setTitleText(m_libraryTitle);
        }
    };
}

void PlaylistPage::setTracks(const QVector<Track> &tracks)
{
    m_tracks = filteredTracks(tracks);
    for (const Track &track : m_tracks)
        m_context.artworkCache.requestArtwork(track);
    if (m_table) {
        m_table->setTracks(m_tracks);
        m_table->setVisible(!m_tracks.isEmpty());
    }
    if (m_emptyLabel)
        m_emptyLabel->setVisible(m_tracks.isEmpty());
    refreshDownloadButton();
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

QString PlaylistPage::shareLink() const
{
    if (m_libraryKind == QLatin1String("spotify"))
        return TrackMenus::spotifyUrl(QStringLiteral("playlist"), m_libraryId);
    if (m_libraryKind == QLatin1String("album") && !m_tracks.isEmpty())
        return TrackMenus::spotifyUrl(QStringLiteral("album"), m_tracks.first().albumId);
    return {};
}

bool PlaylistPage::isSavedToLibrary() const
{
    if (m_libraryKind == QLatin1String("album"))
        return m_context.savedLibrary.isAlbumSaved(m_libraryTitle, m_libraryArtist);
    if (m_libraryKind.isEmpty())
        return m_saveButton && m_saveButton->isChecked();
    return m_context.savedLibrary.isPlaylistSaved(m_libraryKind, m_libraryId, m_libraryTitle);
}

void PlaylistPage::refreshSaveButton()
{
    if (!m_saveButton)
        return;
    const QSignalBlocker blocker(m_saveButton);
    const bool saved = isSavedToLibrary();
    m_saveButton->setChecked(saved);
    const QString label = saved ? QStringLiteral("Saved") : QStringLiteral("Save");
    if (Theme::minimal())
        showAsIcon(m_saveButton, saved ? QStringLiteral("check") : QStringLiteral("plus"), label,
                   saved);
    else
        showAsPill(m_saveButton, saved ? QStringLiteral("check") : QString(), label);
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
        m_context.savedLibrary.setAlbumSaved(m_libraryTitle, m_libraryArtist, nowSaved);
    } else {
        m_context.savedLibrary.setPlaylistSaved(m_libraryKind, m_libraryId,
                                                   m_libraryTitle, nowSaved);
    }
    refreshSaveButton();
}

void PlaylistPage::hideSaveButton()
{
    if (m_saveButton)
        m_saveButton->hide();
}

void PlaylistPage::refreshRadioButton()
{
    if (!m_radioButton)
        return;
    const QString label = QStringLiteral("Start radio");
    if (Theme::minimal())
        showAsIcon(m_radioButton, QStringLiteral("radio"), label, false);
    else
        showAsPill(m_radioButton, QStringLiteral("radio"), label);
}

void PlaylistPage::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::StyleChange) {
        refreshSaveButton();
        refreshRadioButton();
        refreshDownloadButton();
    }
}

void PlaylistPage::refreshDownloadButton()
{
    if (!m_downloadButton)
        return;
    bool allDownloaded = !m_tracks.isEmpty();
    for (const Track &track : m_tracks) {
        if (!m_context.localLibrary.isDownloaded(track)) {
            allDownloaded = false;
            break;
        }
    }
    const QSignalBlocker blocker(m_downloadButton);
    m_downloadButton->setChecked(allDownloaded);
    const QString label = allDownloaded ? QStringLiteral("Downloaded")
                                        : QStringLiteral("Download");
    if (Theme::minimal())
        showAsIcon(m_downloadButton, QStringLiteral("download"), label, allDownloaded);
    else
        showAsPill(m_downloadButton,
                   allDownloaded ? QStringLiteral("check") : QStringLiteral("download"), label);
    m_downloadButton->setEnabled(!m_tracks.isEmpty());
    m_downloadButton->setToolTip(allDownloaded
                                     ? tr("Remove the downloaded copies of these tracks")
                                     : tr("Download these tracks for offline listening"));
}

void PlaylistPage::toggleDownloads()
{
    if (m_tracks.isEmpty())
        return;
    bool allDownloaded = true;
    for (const Track &track : m_tracks) {
        if (!m_context.localLibrary.isDownloaded(track)) {
            allDownloaded = false;
            break;
        }
    }
    if (allDownloaded)
        m_context.backend.downloads()->removeDownloads(m_tracks);
    else
        m_context.backend.downloads()->downloadTracks(m_tracks, m_localPlaylistId);
    refreshDownloadButton();
}

QVector<Track> PlaylistPage::filteredTracks(const QVector<Track> &tracks) const
{
    RadioPreferences prefs;
    prefs.hiddenTrackKeys = m_context.localLibrary.tasteFeedbackKeySet(TasteFeedbackKind::Hide);
    prefs.bannedArtistKeys =
        m_context.localLibrary.tasteFeedbackKeySet(TasteFeedbackKind::BanArtist);
    QVector<Track> result;
    for (const Track &track : tracks) {
        if (tasteEligible(track, prefs))
            result.append(track);
    }
    return result;
}

void PlaylistPage::setup(const QString &badge, const QString &title, const QString &description,
                         const std::function<QString(int, const QString &)> &metaFormatter,
                         const QColor &color1, const QColor &color2,
                         const QString &coverKey, const QVector<Track> &tracks,
                         const QString &coverUrl)
{
    m_metaFormatter = metaFormatter;
    m_tracks = filteredTracks(tracks);
    for (const Track &track : m_tracks)
        m_context.artworkCache.requestArtwork(track);
    if (!coverUrl.isEmpty())
        m_context.artworkCache.requestArtwork(coverKey, coverUrl);
    else if (!tracks.isEmpty())
        m_context.artworkCache.requestArtwork(coverKey, tracks.first().artworkUrl);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_header = new PlaylistHeader(m_context, badge, title, description,
                                  metaFormatter(m_tracks.size(), totalDuration(m_tracks)),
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
    shuffleButton->setToolTip(tr("Shuffle play"));
    shuffleButton->setCursor(Qt::PointingHandCursor);
    shuffleButton->setFixedSize(40, 40);

    auto *saveButton = new QPushButton(QStringLiteral("Save"), toolbar);
    saveButton->setObjectName(QStringLiteral("OutlinePill"));
    saveButton->setCheckable(true);
    saveButton->setCursor(Qt::PointingHandCursor);

    auto *radioButton = new QPushButton(toolbar);
    radioButton->setObjectName(QStringLiteral("OutlinePill"));
    radioButton->setCursor(Qt::PointingHandCursor);
    radioButton->setToolTip(tr("Play a radio station seeded from this page")); // i18n
    m_radioButton = radioButton;
    refreshRadioButton();

    auto *downloadButton = new QPushButton(QStringLiteral("Download"), toolbar);
    downloadButton->setObjectName(QStringLiteral("OutlinePill"));
    downloadButton->setCheckable(true);
    downloadButton->setCursor(Qt::PointingHandCursor);
    m_downloadButton = downloadButton;

    auto *moreButton = new QToolButton(toolbar);
    moreButton->setObjectName(QStringLiteral("IconButton"));
    moreButton->setIcon(Theme::icon(QStringLiteral("more"), Theme::muted(), 20));
    moreButton->setToolTip(tr("More options"));

    auto *viewFrame = new SegmentedTrack(toolbar);
    // Not "Segmented": matching the QSS track rules would make the
    // style paint a square frame under the custom rounded paint.
    viewFrame->setObjectName(QStringLiteral("SegmentedTrack"));
    viewFrame->setFixedHeight(34);
    // No drop-shadow effect here: rendering the styled background into
    // the effect's source pixmap repaints the square QSS frame border
    // under the custom rounded track, squaring its corners.
    auto *viewLayout = new QHBoxLayout(viewFrame);
    viewLayout->setContentsMargins(3, 3, 3, 3);
    viewLayout->setSpacing(3);
    auto *listButton = new SegmentButton(QStringLiteral("List"), viewFrame);
    listButton->setObjectName(QStringLiteral("Segment"));
    listButton->setCheckable(true);
    listButton->setChecked(true);
    auto *compactButton = new SegmentButton(QStringLiteral("Compact"), viewFrame);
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
    toolbarLayout->addWidget(radioButton);
    toolbarLayout->addWidget(downloadButton);
    toolbarLayout->addWidget(moreButton);
    toolbarLayout->addStretch(1);
    toolbarLayout->addWidget(viewFrame);
    root->addWidget(toolbar);

    m_table = new TrackTableView(m_context, this);
    m_table->setTracks(m_tracks);
    root->addWidget(m_table, 1);
    m_emptyLabel = new QLabel(tr("No songs here yet."), this);
    m_emptyLabel->setObjectName(QStringLiteral("SmallMuted"));
    m_emptyLabel->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setContentsMargins(24, 48, 24, 0);
    root->addWidget(m_emptyLabel, 1);
    m_table->setVisible(!m_tracks.isEmpty());
    m_emptyLabel->setVisible(m_tracks.isEmpty());

    PlayerController *player = &m_context.playerController;
    connect(playButton, &QPushButton::clicked, this, [this] {
        if (!m_tracks.isEmpty())
            m_context.playerController.playTrack(m_tracks.first(), m_tracks);
    });
    connect(shuffleButton, &QToolButton::clicked, this, [this] {
        if (m_tracks.isEmpty())
            return;
        PlayerController *controller = &m_context.playerController;
        if (!controller->shuffleEnabled())
            controller->toggleShuffle();
        const int index = QRandomGenerator::global()->bounded(m_tracks.size());
        controller->playTrack(m_tracks.at(index), m_tracks, index);
    });
    m_saveButton = saveButton;
    connect(saveButton, &QPushButton::clicked, this, [this] { toggleLibrarySave(); });
    connect(downloadButton, &QPushButton::clicked, this, [this] { toggleDownloads(); });
    connect(m_context.backend.downloads(), &DownloadManager::downloadsChanged, this,
            [this] { refreshDownloadButton(); });
    refreshDownloadButton();
    connect(radioButton, &QPushButton::clicked, this, [this] {
        if (m_tracks.isEmpty())
            return;
        if (m_libraryKind == QLatin1String("album"))
            m_context.playerController.startRadioForAlbum(m_tracks.first());
        else
            m_context.playerController.startRadio(m_tracks.first());
    });
    connect(&m_context.savedLibrary, &SavedLibrary::libraryChanged, this,
            [this] { refreshSaveButton(); });
    refreshSaveButton();
    connect(m_table, &TrackTableView::trackActivated, this, [this](const Track &track, int row) {
        m_context.playerController.playTrack(track, m_tracks, row);
    });
    connect(m_table, &TrackTableView::likeRequested, player, &PlayerController::toggleLike);
    connect(m_table, &TrackTableView::menuRequested, this, [this](const Track &track,
                                                                 const QPoint &position, int row) {
        TrackMenus::show(m_context, m_table, track, position, -1, m_localPlaylistId, m_tracks, row);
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
    QAction *queueAction = menu->addAction(tr("Add to queue"));
    connect(queueAction, &QAction::triggered, this, [this] {
        for (const Track &track : m_tracks)
            m_context.playerController.addToQueue(track);
    });
    QAction *likeAction = menu->addAction(tr("Save to Liked Songs"));
    connect(likeAction, &QAction::triggered, this, [this] {
        PlayerController *controller = &m_context.playerController;
        for (const Track &track : std::as_const(m_tracks)) {
            if (!controller->isLiked(track))
                controller->toggleLike(track);
        }
    });
    QAction *downloadAction = menu->addAction(tr("Download playlist as mp3"));
    connect(menu, &QMenu::aboutToShow, downloadAction, [this, downloadAction] {
        bool anyDownloadable = false;
        for (const Track &track : m_tracks) {
            if (track.source == TrackSource::Spotify || track.source == TrackSource::YouTube) {
                anyDownloadable = true;
                break;
            }
        }
        downloadAction->setEnabled(anyDownloadable && !m_tracks.isEmpty());
    });
    connect(downloadAction, &QAction::triggered, this, [this] {
        int downloadable = 0;
        for (const Track &track : m_tracks) {
            if (track.source == TrackSource::Spotify || track.source == TrackSource::YouTube)
                ++downloadable;
        }
        moodify::Backend::instance()->downloader()->enqueue(m_tracks);
        emit PlayerController::instance()->noticeShown(
            QStringLiteral("Downloading %1 songs to %2…")
                .arg(downloadable)
                .arg(moodify::SpotifyDownloader::targetDir()));
    });
    QAction *openFolderAction = menu->addAction(tr("Open download folder"));
    connect(openFolderAction, &QAction::triggered, this, [] {
        const QString dir = moodify::SpotifyDownloader::targetDir();
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    menu->addSeparator();
    QAction *artistAction = menu->addAction(tr("Go to artist"));
    connect(artistAction, &QAction::triggered, this, [this] {
        if (!m_tracks.isEmpty())
            m_context.navigation.openArtistRequested(m_tracks.first().artist);
    });
    QAction *albumAction = menu->addAction(tr("Go to album"));
    connect(albumAction, &QAction::triggered, this, [this] {
        if (!m_tracks.isEmpty())
            m_context.navigation.openAlbumRequested(m_tracks.first().album);
    });
    QAction *copyAction = menu->addAction(tr("Copy link"));
    connect(menu, &QMenu::aboutToShow, copyAction,
            [this, copyAction] { copyAction->setEnabled(!shareLink().isEmpty()); });
    connect(copyAction, &QAction::triggered, this,
            [this] { QApplication::clipboard()->setText(shareLink()); });
    QAction *copyMoodifyAction = menu->addAction(tr("Copy Moodify share link"));
    connect(copyMoodifyAction, &QAction::triggered, this, [this] {
        const QString title = m_libraryTitle.isEmpty() ? QStringLiteral("Playlist") : m_libraryTitle;
        QApplication::clipboard()->setText(
            moodify::encodeShareLink(moodify::sharedPlaylistFromTracks(title, m_tracks)));
    });
    QAction *exportAction = menu->addAction(tr("Export playlist file…"));
    connect(exportAction, &QAction::triggered, this, [this] {
        const QString title = m_libraryTitle.isEmpty() ? QStringLiteral("Playlist") : m_libraryTitle;
        const QString path = QFileDialog::getSaveFileName(
            this, tr("Export playlist file"),
            title + QStringLiteral(".moodify-playlist.json"),
            tr("Moodify playlists (*.moodify-playlist.json)"));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(moodify::sharedPlaylistToJson(
                moodify::sharedPlaylistFromTracks(title, m_tracks)));
        }
    });
    moreButton->setMenu(menu);
    moreButton->setPopupMode(QToolButton::InstantPopup);
}
