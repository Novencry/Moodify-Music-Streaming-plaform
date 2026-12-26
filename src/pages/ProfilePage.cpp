#include "ProfilePage.h"
#include "AppContext.h"

#include "AvatarWidget.h"
#include "CardActions.h"
#include "CardFactory.h"
#include "ListeningStats.h"
#include "LocalLibrary.h"
#include "MediaCardWidget.h"
#include "PlayerController.h"
#include "Theme.h"
#include "TrackRegistry.h"
#include "TrackRowWidget.h"
#include "UserProfile.h"

#include <QFrame>
#include <QHBoxLayout>
#include "ModalDialog.h"
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShowEvent>
#include <QVBoxLayout>


using namespace moodify;
namespace {

void clearLayout(QLayout *layout)
{
    if (!layout)
        return;
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget())
            widget->deleteLater();
        delete item;
    }
}

constexpr int kSideBySideWidth = 580;
constexpr qint64 kMonthSecs = 30LL * 24 * 60 * 60;

void addCard(moodify::AppContext &context, QHBoxLayout *row, const CardData &data, QWidget *parent)
{
    auto *card = new MediaCardWidget(context, parent);
    card->setData(data);
    QObject::connect(card, &MediaCardWidget::activated, card,
                     [&context, data] { openCard(context, data); });
    QObject::connect(card, &MediaCardWidget::playRequested, card,
                     [&context, data] { playCard(context, data); });
    row->addWidget(card);
}

QColor hashColor(const QString &seed, int shift)
{
    const uint h = uint(qHash(seed)) >> shift;
    return QColor::fromHsv(int(h % 360), 165, 195);
}

} // namespace

ProfilePage::ProfilePage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 24);
    layout->setSpacing(22);

    // ---- Header: avatar + persistent identity --------------------
    auto *header = new QWidget(content);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(32, 28, 32, 8);
    headerLayout->setSpacing(24);

    auto *avatar = new AvatarWidget(header);
    avatar->setFixedSize(150, 150);
    m_avatar = avatar;
    connect(avatar, &AvatarWidget::avatarChanged, this,
            [this](const QPixmap &pixmap) { m_context.userProfile.setAvatar(pixmap); });

    auto *identity = new QVBoxLayout;
    identity->setSpacing(4);
    identity->addStretch(1);
    auto *tag = new QLabel(QStringLiteral("Profile"), header);
    tag->setFont(Theme::font(11, QFont::Bold));
    tag->setStyleSheet(QStringLiteral("color:%1; letter-spacing:1px;")
                           .arg(Theme::panelMuted(tag).name()));
    auto *name = new QLabel(header);
    name->setObjectName(QStringLiteral("PageTitle"));
    name->setFont(Theme::font(46, QFont::Black));
    auto *bio = new QLabel(header);
    bio->setObjectName(QStringLiteral("MutedLabel"));
    bio->setFont(Theme::font(13));
    bio->setWordWrap(true);
    auto *stats = new QLabel(header);
    stats->setObjectName(QStringLiteral("MutedLabel"));
    stats->setFont(Theme::font(13));
    m_tagLabel = tag;
    m_nameLabel = name;
    m_bioLabel = bio;
    m_statsLabel = stats;

    auto *editButton = new QPushButton(QStringLiteral("Edit profile"), header);
    editButton->setObjectName(QStringLiteral("OutlinePill"));
    editButton->setCursor(Qt::PointingHandCursor);
    editButton->setFixedWidth(130);
    connect(editButton, &QPushButton::clicked, this, [this] { editProfile(); });

    auto *wrappedButton = new QPushButton(QStringLiteral("Your year in music"), header);
    wrappedButton->setObjectName(QStringLiteral("OutlinePill"));
    wrappedButton->setCursor(Qt::PointingHandCursor);
    wrappedButton->setFixedWidth(170);
    connect(wrappedButton, &QPushButton::clicked, this,
            [this] { emit openWrappedRequested(); });

    identity->addWidget(tag);
    identity->addWidget(name);
    identity->addWidget(bio);
    identity->addWidget(stats);
    identity->addSpacing(10);
    m_headerButtons = new QBoxLayout(QBoxLayout::TopToBottom);
    m_headerButtons->addWidget(editButton);
    m_headerButtons->addWidget(wrappedButton);
    m_headerButtons->addStretch(1);
    identity->addLayout(m_headerButtons);
    identity->addStretch(1);

    headerLayout->addWidget(avatar);
    headerLayout->addLayout(identity, 1);
    layout->addWidget(header);

    // ---- Top tracks this month (from ListeningStats) -------------
    auto *tracksSection = new QWidget(content);
    auto *tracksLayout = new QVBoxLayout(tracksSection);
    tracksLayout->setContentsMargins(32, 0, 32, 0);
    tracksLayout->setSpacing(8);
    auto *tracksTitle = new QLabel(QStringLiteral("Top tracks this month"), tracksSection);
    tracksTitle->setObjectName(QStringLiteral("SectionTitle"));
    tracksLayout->addWidget(tracksTitle);

    auto *tracksCard = new QFrame(tracksSection);
    tracksCard->setObjectName(QStringLiteral("Card"));
    tracksCard->setProperty("plainList", true);
    m_topTracksLayout = new QVBoxLayout(tracksCard);
    m_topTracksLayout->setContentsMargins(12, 8, 12, 8);
    m_topTracksLayout->setSpacing(0);
    tracksLayout->addWidget(tracksCard);
    layout->addWidget(tracksSection);

    // ---- Top artists (opt-in via Settings → Social) --------------
    m_topArtistsSection = new QWidget(content);
    auto *artistsLayout = new QVBoxLayout(m_topArtistsSection);
    artistsLayout->setContentsMargins(32, 0, 32, 0);
    artistsLayout->setSpacing(10);
    auto *artistsTitle = new QLabel(QStringLiteral("Top artists this month"), m_topArtistsSection);
    artistsTitle->setObjectName(QStringLiteral("SectionTitle"));
    artistsLayout->addWidget(artistsTitle);
    auto *artistsScroll = new QScrollArea(m_topArtistsSection);
    artistsScroll->setWidgetResizable(true);
    artistsScroll->setFrameShape(QFrame::NoFrame);
    artistsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    artistsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    artistsScroll->setFixedHeight(208 + Theme::scaled(38));
    auto *artistsContainer = new QWidget(artistsScroll);
    m_topArtistsRow = new QHBoxLayout(artistsContainer);
    m_topArtistsRow->setContentsMargins(0, 0, 0, 0);
    m_topArtistsRow->setSpacing(12);
    artistsScroll->setWidget(artistsContainer);
    artistsLayout->addWidget(artistsScroll);
    layout->addWidget(m_topArtistsSection);

    // ---- Your playlists ------------------------------------------
    auto *playlistsSection = new QWidget(content);
    auto *playlistsLayout = new QVBoxLayout(playlistsSection);
    playlistsLayout->setContentsMargins(32, 0, 32, 0);
    playlistsLayout->setSpacing(10);
    auto *playlistsTitle = new QLabel(QStringLiteral("Your playlists"), playlistsSection);
    playlistsTitle->setObjectName(QStringLiteral("SectionTitle"));
    playlistsLayout->addWidget(playlistsTitle);
    m_playlistsEmptyLabel = new QLabel(
        QStringLiteral("Playlists you create or save will appear here."), playlistsSection);
    m_playlistsEmptyLabel->setObjectName(QStringLiteral("MutedLabel"));
    playlistsLayout->addWidget(m_playlistsEmptyLabel);
    auto *playlistsScroll = new QScrollArea(playlistsSection);
    playlistsScroll->setWidgetResizable(true);
    playlistsScroll->setFrameShape(QFrame::NoFrame);
    playlistsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    playlistsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    playlistsScroll->setFixedHeight(208 + Theme::scaled(38));
    auto *playlistsContainer = new QWidget(playlistsScroll);
    m_playlistsRow = new QHBoxLayout(playlistsContainer);
    m_playlistsRow->setContentsMargins(0, 0, 0, 0);
    m_playlistsRow->setSpacing(12);
    playlistsScroll->setWidget(playlistsContainer);
    playlistsLayout->addWidget(playlistsScroll);
    layout->addWidget(playlistsSection);

    layout->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll);

    connect(&m_context.userProfile, &UserProfile::profileChanged, this, [this] { refreshHeader(); });
    connect(&m_context.localLibrary, &LocalLibrary::libraryChanged, this, [this] { refresh(); });
    connect(&m_context.playerController, &PlayerController::listeningStatsChanged, this,
            [this] { rebuildTopTracks(); rebuildTopArtists(); refreshHeader(); });
    connect(&m_context.playerController, &PlayerController::playHistoryChanged, this,
            [this] { rebuildTopTracks(); });

    refresh();
}

void ProfilePage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void ProfilePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    arrange();
}

void ProfilePage::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::StyleChange)
        arrange();
}

// Minimal puts the header buttons side by side where they fit, and drops the
// frame around the top tracks along with its padding.
void ProfilePage::arrange()
{
    if (!m_headerButtons || !m_topTracksLayout)
        return;
    const bool minimal = Theme::minimal();
    m_headerButtons->setDirection(minimal && width() >= kSideBySideWidth
                                      ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    m_headerButtons->setSpacing(minimal ? 8 : 10);
    m_topTracksLayout->setContentsMargins(minimal ? 0 : 12, 8, minimal ? 0 : 12, 8);
}

void ProfilePage::refresh()
{
    refreshHeader();
    rebuildTopTracks();
    rebuildTopArtists();
    rebuildPlaylists();
}

void ProfilePage::refreshHeader()
{
    UserProfile *profile = &m_context.userProfile;
    const QString name = profile->displayName();
    if (m_nameLabel)
        m_nameLabel->setText(name);
    if (m_tagLabel) {
        const bool fromSpotify = profile->localName().isEmpty() && !profile->spotifyName().isEmpty();
        m_tagLabel->setText(fromSpotify ? QStringLiteral("Spotify Profile")
                                        : QStringLiteral("Profile"));
    }
    if (m_bioLabel) {
        m_bioLabel->setText(profile->bio());
        m_bioLabel->setVisible(!profile->bio().isEmpty());
    }
    if (m_avatar) {
        const QPixmap avatar = profile->avatar();
        if (!avatar.isNull()) {
            m_avatar->setAvatar(avatar);
        } else {
            m_avatar->setAvatar(QPixmap());
            m_avatar->setIdentity(name, hashColor(name, 0), hashColor(name, 8));
        }
    }
    if (m_statsLabel) {
        const int playlistCount = int(m_context.localLibrary.playlists().size())
                                  + int(m_spotifyPlaylists.size());
        const int likedCount = int(m_context.localLibrary.likedTracks().size());
        ListeningStats *stats = m_context.playerController.listeningStats();
        const int plays = stats ? stats->totalPlays() : 0;
        m_statsLabel->setText(QStringLiteral("%1 playlists  •  %2 liked songs  •  %3 plays")
                                  .arg(QLocale::system().toString(playlistCount),
                                       QLocale::system().toString(likedCount),
                                       QLocale::system().toString(plays)));
    }
}

void ProfilePage::rebuildTopTracks()
{
    clearLayout(m_topTracksLayout);
    ListeningStats *stats = m_context.playerController.listeningStats();
    const qint64 since = QDateTime::currentSecsSinceEpoch() - kMonthSecs;
    const QVector<TopTrack> tops = stats ? stats->topTracks(5, since) : QVector<TopTrack>();
    if (tops.isEmpty()) {
        auto *empty = new QLabel(
            QStringLiteral("Nothing yet. Play some songs and your top tracks "
                           "this month will appear here."),
            m_topTracksLayout->parentWidget());
        empty->setObjectName(QStringLiteral("MutedLabel"));
        const int inset = Theme::minimal() ? 0 : 12;
        empty->setContentsMargins(inset, 10, inset, 10);
        m_topTracksLayout->addWidget(empty);
        return;
    }
    QVector<Track> context;
    context.reserve(tops.size());
    for (const TopTrack &row : tops)
        context.append(row.track);
    for (int i = 0; i < tops.size(); ++i) {
        auto *rowWidget = new TrackRowWidget(m_context, m_topTracksLayout->parentWidget());
        rowWidget->setTrack(tops.at(i).track, i + 1, true, true);
        connect(rowWidget, &TrackRowWidget::playRequested, this,
                [this, context](const Track &track) {
                    m_context.playerController.playTrack(track, context);
                });
        m_topTracksLayout->addWidget(rowWidget);
    }
}

void ProfilePage::rebuildTopArtists()
{
    clearLayout(m_topArtistsRow);
    ListeningStats *stats = m_context.playerController.listeningStats();
    const qint64 since = QDateTime::currentSecsSinceEpoch() - kMonthSecs;
    const QVector<TopArtist> artists = stats ? stats->topArtists(10, since) : QVector<TopArtist>();
    bool any = false;
    for (const TopArtist &artist : artists) {
        const QVector<Track> known = m_context.trackRegistry.tracksByArtist(artist.name);
        if (known.isEmpty())
            continue;
        CardData card = artistCardForTrack(known.first());
        card.subtitle = QStringLiteral("%1 plays").arg(artist.plays);
        addCard(m_context, m_topArtistsRow, card, m_topArtistsRow->parentWidget());
        any = true;
    }
    m_topArtistsRow->addStretch(1);
    // The section only earns its space once there is listening data.
    m_topArtistsSection->setVisible(any);
}

void ProfilePage::rebuildPlaylists()
{
    clearLayout(m_playlistsRow);

    bool any = false;
    QWidget *container = m_playlistsRow->parentWidget();

    // Liked Songs (local, persistent); on-device likes only; Spotify
    // saved tracks are the separate "Spotify Liked Songs" playlist.
    const QVector<Track> liked = m_context.localLibrary.likedTracks();
    {
        CardData card;
        card.title = QStringLiteral("Liked Songs");
        card.subtitle = QStringLiteral("Local • %1 songs").arg(liked.size());
        card.kind = CardData::Playlist;
        card.externalKind = QStringLiteral("liked");
        card.representative = liked.value(0);
        card.coverKey = card.representative.coverKey;
        card.color1 = card.representative.color1.isValid() ? card.representative.color1
                                                           : QColor("#7B4DFF");
        card.color2 = card.representative.color2.isValid() ? card.representative.color2
                                                           : QColor("#FF5DA2");
        addCard(m_context, m_playlistsRow, card, container);
        any = true;
    }

    // The user's own local playlists.
    const QVector<LocalPlaylist> playlists = m_context.localLibrary.playlists();
    for (const LocalPlaylist &playlist : playlists) {
        const QVector<Track> tracks = m_context.localLibrary.tracks(playlist.id);
        CardData card;
        card.title = playlist.name;
        card.subtitle = QStringLiteral("Playlist • %1 songs").arg(tracks.size());
        card.kind = CardData::Playlist;
        card.externalKind = QStringLiteral("local");
        card.externalId = QString::number(playlist.id);
        card.representative = tracks.value(0);
        card.coverKey = !playlist.firstCoverKey.isEmpty() ? playlist.firstCoverKey
                                                          : playlist.name;
        card.color1 = card.representative.color1.isValid() ? card.representative.color1
                                                           : hashColor(playlist.name, 0);
        card.color2 = card.representative.color2.isValid() ? card.representative.color2
                                                           : hashColor(playlist.name, 8);
        addCard(m_context, m_playlistsRow, card, container);
        any = true;
    }

    // Connected Spotify playlists.
    for (const RemotePlaylist &playlist : m_spotifyPlaylists) {
        CardData card;
        card.title = playlist.name;
        card.subtitle = playlist.owner.isEmpty() ? QStringLiteral("Spotify")
                                                 : playlist.owner;
        card.kind = CardData::Playlist;
        card.externalKind = QStringLiteral("spotify");
        card.externalId = playlist.id;
        card.coverKey = playlist.imageUrl.isEmpty() ? playlist.name : playlist.imageUrl;
        card.color1 = hashColor(playlist.name, 0);
        card.color2 = hashColor(playlist.name, 8);
        addCard(m_context, m_playlistsRow, card, container);
        any = true;
    }

    // Keep the trailing stretch last so cards pack left.
    m_playlistsRow->addStretch(1);
    if (m_playlistsEmptyLabel)
        m_playlistsEmptyLabel->setVisible(!any);
}

void ProfilePage::editProfile()
{
    UserProfile *profile = &m_context.userProfile;
    bool ok = false;
    const QString name = ModalDialog::getText(this, tr("Edit profile"),
                                              tr("Display name"),
                                              profile->localName(), QStringLiteral("OK"), &ok);
    if (!ok)
        return;
    profile->setDisplayName(name);

    const QString bio = ModalDialog::getMultiLineText(this, tr("Edit profile"),
                                                      tr("Bio"), profile->bio(),
                                                      tr("OK"), &ok);
    if (!ok)
        return;
    profile->setBio(bio);
}

void ProfilePage::setAccountName(const QString &name)
{
    if (!name.trimmed().isEmpty())
        m_context.userProfile.setSpotifyName(name);
}

void ProfilePage::setSpotifyPlaylists(const QVector<RemotePlaylist> &playlists)
{
    m_spotifyPlaylists = playlists;
    rebuildPlaylists();
    refreshHeader();
}
