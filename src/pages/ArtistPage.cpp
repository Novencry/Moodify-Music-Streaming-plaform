#include "ArtistPage.h"
#include "AppContext.h"

#include "Backend.h"
#include "CardActions.h"
#include "CardFactory.h"
#include "CoverWidget.h"
#include "MediaCardWidget.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "Theme.h"
#include "TrackRowWidget.h"

#include <QApplication>
#include <QButtonGroup>
#include <QDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLinearGradient>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>
#include <QLocale>
#include <QMenu>
#include <QSignalBlocker>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadialGradient>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>


using namespace moodify;
namespace {

QColor mixColor(const QColor &a, const QColor &b, qreal t)
{
    return QColor(int(a.red() + (b.red() - a.red()) * t),
                  int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t));
}

QHash<QString, QPixmap> &deezerBannerCache()
{
    static QHash<QString, QPixmap> cache;
    return cache;
}

class ArtistBanner : public QWidget
{
public:
    ArtistBanner(moodify::AppContext &context, const ArtistInfo &artist, QWidget *parent,
                 std::function<void(const QPixmap &)> onImageLoaded = {})
        : QWidget(parent)
        , m_context(context)
        , m_artist(artist)
        , m_onImageLoaded(std::move(onImageLoaded))
    {
        setFixedHeight(320);
        fetchBannerImage();
    }

    const QPixmap &bannerPixmap() const { return m_banner; }

private:


    void fetchBannerImage()
    {
        const QString cacheKey = m_artist.name.trimmed().toLower();
        if (const auto it = deezerBannerCache().constFind(cacheKey);
            it != deezerBannerCache().constEnd()) {
            m_banner = it.value();
            if (m_onImageLoaded)
                m_onImageLoaded(m_banner);
            return;
        }

        QNetworkAccessManager *network = m_context.backend.network();
        if (!network)
            return;

        QUrl url(QStringLiteral("https://api.deezer.com/search/artist"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("q"), m_artist.name);
        query.addQueryItem(QStringLiteral("limit"), QStringLiteral("5"));
        url.setQuery(query);

        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          QStringLiteral("Moodify/1.0 (Windows)"));
        request.setTransferTimeout(12000);
        QNetworkReply *reply = network->get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, cacheKey] {
            QString imageUrl;
            if (reply->error() == QNetworkReply::NoError) {
                const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
                const QJsonArray data = document.object().value(QStringLiteral("data")).toArray();
                for (const QJsonValue &value : data) {
                    const QJsonObject candidate = value.toObject();
                    if (candidate.value(QStringLiteral("name")).toString().trimmed()
                            .compare(m_artist.name.trimmed(), Qt::CaseInsensitive) == 0) {
                        imageUrl = candidate.value(QStringLiteral("picture_xl")).toString();
                        break;
                    }
                }
            }
            reply->deleteLater();
            if (imageUrl.isEmpty())
                return;

            QNetworkAccessManager *imageNetwork = m_context.backend.network();
            if (!imageNetwork)
                return;
            QNetworkRequest bannerRequest{QUrl(imageUrl)};
            bannerRequest.setHeader(QNetworkRequest::UserAgentHeader,
                                    QStringLiteral("Moodify/1.0 (Windows)"));
            bannerRequest.setTransferTimeout(15000);
            QNetworkReply *imageReply = imageNetwork->get(bannerRequest);
            connect(imageReply, &QNetworkReply::finished, this,
                    [this, imageReply, cacheKey] {
                        QPixmap pixmap;
                        if (imageReply->error() == QNetworkReply::NoError)
                            pixmap.loadFromData(imageReply->readAll());
                        imageReply->deleteLater();
                        if (pixmap.isNull())
                            return;
                        // Bound the static cache: full-size banners are
                        // ~4 MB each and were retained for every artist
                        // ever viewed. Downscale to banner size and cap
                        // the number of retained artists.
                        if (pixmap.width() > 512 || pixmap.height() > 512)
                            pixmap = pixmap.scaled(512, 512, Qt::KeepAspectRatio,
                                                   Qt::SmoothTransformation);
                        QHash<QString, QPixmap> &bannerCache = deezerBannerCache();
                        if (!bannerCache.contains(cacheKey) && bannerCache.size() >= 32)
                            bannerCache.clear();
                        bannerCache.insert(cacheKey, pixmap);
                        qInfo() << "Artist banner loaded from Deezer for" << m_artist.name;
                        m_banner = pixmap;
                        m_bgCache = QPixmap();
                        update();
                        if (m_onImageLoaded)
                            m_onImageLoaded(m_banner);
                    });
        });
    }

protected:
    // Background (banner + gradients + glow + placeholder initials) is
    // baked into a pixmap keyed by bucketed size/banner/colors, instead
    // of being rebuilt in gradients on every paint. Banner scaling is
    // bucketed to 16px so resize drags don't re-scale per tick.
    void ensureBackground()
    {
        const QSize bucket(qMax(16, ((width() + 15) / 16) * 16),
                           qMax(16, ((height() + 15) / 16) * 16));
        const quint64 bannerKey = m_banner.isNull() ? 0 : m_banner.cacheKey();
        if (!m_bgCache.isNull() && m_bgCacheForSize == bucket
            && m_bgCacheBannerKey == bannerKey && m_bgCacheColor1 == m_artist.color1
            && m_bgCacheColor2 == m_artist.color2)
            return;

        QPixmap bg(bucket);
        QPainter painter(&bg);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        const bool hasBanner = !m_banner.isNull();
        if (hasBanner) {
            const QPixmap scaled = m_banner.scaled(bucket, Qt::KeepAspectRatioByExpanding,
                                                   Qt::SmoothTransformation);
            const QRect source((scaled.width() - bucket.width()) / 2,
                               (scaled.height() - bucket.height()) / 2, bucket.width(),
                               bucket.height());
            painter.drawPixmap(QRect(QPoint(0, 0), bucket), scaled, source);
        }

        QLinearGradient gradient(0, 0, bucket.width(), bucket.height());
        QColor top = m_artist.color1.darker(120);
        QColor mid = mixColor(m_artist.color1, m_artist.color2, 0.45);
        QColor bottom("#14141C");
        if (hasBanner) {
            top.setAlpha(120);
            mid.setAlpha(150);
            bottom.setAlpha(242);
        }
        gradient.setColorAt(0.0, top);
        gradient.setColorAt(0.55, mid);
        gradient.setColorAt(1.0, bottom);
        painter.fillRect(QRect(QPoint(0, 0), bucket), gradient);

        QRadialGradient glow(QPointF(bucket.width() * 0.78, bucket.height() * 0.15),
                             bucket.width() * 0.5);
        glow.setColorAt(0.0, QColor(m_artist.color2.red(), m_artist.color2.green(),
                                    m_artist.color2.blue(), hasBanner ? 55 : 110));
        glow.setColorAt(1.0, QColor(0, 0, 0, 0));
        painter.fillRect(QRect(QPoint(0, 0), bucket), glow);

        if (!hasBanner) {
            painter.setFont(Theme::font(170, QFont::Black));
            painter.setPen(QColor(255, 255, 255, 18));
            painter.drawText(QRect(QPoint(0, 0), bucket).adjusted(0, -30, -30, 0),
                             Qt::AlignRight | Qt::AlignVCenter,
                             Theme::initials(m_artist.name));
        }
        painter.end();

        m_bgCache = bg;
        m_bgCacheForSize = bucket;
        m_bgCacheBannerKey = bannerKey;
        m_bgCacheColor1 = m_artist.color1;
        m_bgCacheColor2 = m_artist.color2;
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        ensureBackground();
        painter.drawPixmap(rect(), m_bgCache);

        const int left = 24;
        const int listenersY = height() - 48;
        const int nameY = height() - 118;
        const int verifiedY = height() - 150;

        QFont nameFont = Theme::font(54, QFont::Black);
        painter.setFont(nameFont);
        painter.setPen(QColor("#FFFFFF"));
        if (m_nameCacheWidth != width()) {
            const QFontMetrics nameMetrics(nameFont);
            m_nameCache = nameMetrics.elidedText(m_artist.name, Qt::ElideRight, width() - 48);
            m_nameCacheWidth = width();
        }
        painter.drawText(QRect(left, nameY, width() - 48, 64), Qt::AlignLeft | Qt::AlignVCenter,
                         m_nameCache);

        if (m_artist.verified) {
            const int badgeCenterY = verifiedY + 12;
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor("#3D91F4"));
            painter.drawEllipse(QPointF(left + 10, badgeCenterY), 10, 10);
            const QPixmap check = Theme::iconPixmap(QStringLiteral("check"), Qt::white, 11);
            painter.drawPixmap(left + 10 - check.width() / 2, badgeCenterY - check.height() / 2,
                               check);
            painter.setFont(Theme::font(13, QFont::DemiBold));
            painter.setPen(Theme::text());
            painter.drawText(QRect(left + 26, verifiedY, width() - 50, 24),
                             Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Verified Artist"));
        }

        painter.setFont(Theme::font(13));
        painter.setPen(Theme::muted());
        if (m_artist.monthlyListeners > 0) {
            if (m_listenersCache.isEmpty()) {
                static const QLocale kLocale(QLocale::English);
                m_listenersCache = QStringLiteral("%1 monthly listeners")
                                       .arg(kLocale.toString(m_artist.monthlyListeners));
            }
            painter.drawText(QRect(left, listenersY, width() - 48, 20),
                             Qt::AlignLeft | Qt::AlignVCenter, m_listenersCache);
        }
    }

private:
    moodify::AppContext &m_context;
    ArtistInfo m_artist;
    std::function<void(const QPixmap &)> m_onImageLoaded;
    QPixmap m_banner;
    QPixmap m_bgCache;
    QSize m_bgCacheForSize;
    quint64 m_bgCacheBannerKey = 0;
    QColor m_bgCacheColor1;
    QColor m_bgCacheColor2;
    QString m_nameCache;
    int m_nameCacheWidth = -1;
    QString m_listenersCache;
};

class ClickableFrame : public QFrame
{
public:
    using QFrame::QFrame;
    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
        QFrame::mouseReleaseEvent(event);
    }
};

}

ArtistPage::ArtistPage(moodify::AppContext &context, const ArtistInfo &artist,
                       const QVector<Track> &extraTracks, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
    , m_artist(artist)
{
    for (const Track &track : m_context.sampleData.tracks()) {
        if (track.artist == m_artist.name)
            m_artistTracks.append(track);
    }

    for (const Track &track : extraTracks) {
        bool known = false;
        for (const Track &existing : m_artistTracks) {
            if (existing == track) {
                known = true;
                break;
            }
        }
        if (!known)
            m_artistTracks.append(track);
    }
    std::sort(m_artistTracks.begin(), m_artistTracks.end(),
              [](const Track &a, const Track &b) { return a.playCount > b.playCount; });

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    auto *banner = new ArtistBanner(
        m_context, m_artist, content, [this](const QPixmap &pixmap) {
            if (m_aboutAvatar)
                m_aboutAvatar->setCover(pixmap);
        });
    contentLayout->addWidget(banner);

    auto *actions = new QWidget(content);
    auto *actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(24, 14, 24, 14);
    actionLayout->setSpacing(14);

    auto *playButton = new QPushButton(actions);
    playButton->setFixedSize(56, 56);
    playButton->setCursor(Qt::PointingHandCursor);
    playButton->setIcon(Theme::icon(QStringLiteral("play"), Qt::black, 24));
    playButton->setIconSize(QSize(24, 24));
    playButton->setObjectName(QStringLiteral("HeroPlay"));

    auto *followButton = new QPushButton(QStringLiteral("Follow"), actions);
    followButton->setObjectName(QStringLiteral("OutlinePill"));
    followButton->setCheckable(true);
    followButton->setCursor(Qt::PointingHandCursor);

    auto *moreButton = new QToolButton(actions);
    moreButton->setObjectName(QStringLiteral("IconButton"));
    moreButton->setIcon(Theme::icon(QStringLiteral("more"), Theme::muted(), 22));
    moreButton->setFixedSize(40, 40);

    actionLayout->addWidget(playButton);
    actionLayout->addWidget(followButton);
    actionLayout->addWidget(moreButton);
    actionLayout->addStretch(1);
    contentLayout->addWidget(actions);


    auto *popular = new QWidget(content);
    auto *popularLayout = new QVBoxLayout(popular);
    popularLayout->setContentsMargins(24, 6, 24, 12);
    popularLayout->setSpacing(4);
    auto *popularTitle = new QLabel(QStringLiteral("Popular"), popular);
    popularTitle->setObjectName(QStringLiteral("SectionTitle"));
    popularLayout->addWidget(popularTitle);
    for (int i = 0; i < qMin(5, m_artistTracks.size()); ++i) {
        const Track track = m_artistTracks.at(i);
        auto *row = new TrackRowWidget(m_context, popular);
        row->setTrack(track, i + 1, true, true);
        connect(row, &TrackRowWidget::playRequested, this, [this](const Track &selected) {
            m_context.playerController.playTrack(selected, m_artistTracks);
        });
        popularLayout->addWidget(row);
    }
    contentLayout->addWidget(popular);


    auto *discography = new QWidget(content);
    auto *discoLayout = new QVBoxLayout(discography);
    discoLayout->setContentsMargins(24, 10, 24, 16);
    discoLayout->setSpacing(12);
    auto *discoTitle = new QLabel(QStringLiteral("Discography"), discography);
    discoTitle->setObjectName(QStringLiteral("SectionTitle"));
    discoLayout->addWidget(discoTitle);

    auto *filters = new QHBoxLayout;
    filters->setSpacing(8);
    auto *popularReleases = new QPushButton(QStringLiteral("Popular releases"), discography);
    auto *albumsButton = new QPushButton(QStringLiteral("Albums"), discography);
    auto *singlesButton = new QPushButton(QStringLiteral("Singles and EPs"), discography);
    for (QPushButton *button : {popularReleases, albumsButton, singlesButton}) {
        button->setProperty("chip", true);
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedHeight(30);
        filters->addWidget(button);
    }
    popularReleases->setChecked(true);
    auto *filterGroup = new QButtonGroup(this);
    filterGroup->setExclusive(true);
    filterGroup->addButton(popularReleases, 0);
    filterGroup->addButton(albumsButton, 1);
    filterGroup->addButton(singlesButton, 2);
    filters->addStretch(1);
    discoLayout->addLayout(filters);

    m_gridContainer = new QWidget(discography);
    m_grid = new QGridLayout(m_gridContainer);
    m_grid->setContentsMargins(0, 4, 0, 0);
    m_grid->setHorizontalSpacing(12);
    m_grid->setVerticalSpacing(12);
    discoLayout->addWidget(m_gridContainer);
    contentLayout->addWidget(discography);


    auto *aboutWrapper = new QWidget(content);
    auto *aboutWrapperLayout = new QHBoxLayout(aboutWrapper);
    aboutWrapperLayout->setContentsMargins(24, 6, 24, 24);
    auto *about = new ClickableFrame(aboutWrapper);
    about->setObjectName(QStringLiteral("Card"));
    about->setCursor(Qt::PointingHandCursor);
    about->onClick = [this] { showBioDialog(); };
    auto *aboutLayout = new QHBoxLayout(about);
    aboutLayout->setContentsMargins(16, 16, 16, 16);
    aboutLayout->setSpacing(16);
    m_aboutAvatar = new CoverWidget(m_context, about);
    m_aboutAvatar->setFixedSize(96, 96);
    m_aboutAvatar->setCircular(true);
    m_aboutAvatar->setCover(m_artist.name, m_artist.color1, m_artist.color2);
    aboutLayout->addWidget(m_aboutAvatar);
    if (!banner->bannerPixmap().isNull())
        m_aboutAvatar->setCover(banner->bannerPixmap());
    auto *aboutText = new QVBoxLayout;
    aboutText->setSpacing(4);
    auto *aboutTitle = new QLabel(QStringLiteral("About"), about);
    aboutTitle->setFont(Theme::font(17, QFont::Bold));
    auto *bio = new QLabel(m_artist.bio, about);
    bio->setObjectName(QStringLiteral("MutedLabel"));
    bio->setWordWrap(true);
    bio->setMaximumWidth(720);
    auto *readMore = new QLabel(QStringLiteral("Read more"), about);
    readMore->setObjectName(QStringLiteral("AccentLink"));
    aboutText->addWidget(aboutTitle);
    aboutText->addWidget(bio);
    aboutText->addWidget(readMore);
    aboutLayout->addLayout(aboutText, 1);
    aboutWrapperLayout->addWidget(about, 1);
    contentLayout->addWidget(aboutWrapper);
    contentLayout->addStretch(1);

    scroll->setWidget(content);
    root->addWidget(scroll);

    connect(playButton, &QPushButton::clicked, this, [this] {
        if (!m_artistTracks.isEmpty())
            m_context.playerController.playTrack(m_artistTracks.first(), m_artistTracks);
    });    const auto refreshFollow = [this, followButton] {
        const QSignalBlocker blocker(followButton);
        const bool following = m_context.savedLibrary.isArtistSaved(m_artist.name);
        followButton->setChecked(following);
        followButton->setText(following ? QStringLiteral("Following") : QStringLiteral("Follow"));
        followButton->setIcon(following
                                  ? Theme::icon(QStringLiteral("check"), Theme::green(), 14)
                                  : QIcon());
        followButton->setToolTip(following ? QStringLiteral("Remove from Your Library")
                                           : QStringLiteral("Add to Your Library"));
    };
    connect(followButton, &QPushButton::clicked, this, [this, refreshFollow] {
        m_context.savedLibrary.setArtistSaved(
            m_artist.name, !m_context.savedLibrary.isArtistSaved(m_artist.name));
        refreshFollow();
    });
    connect(&m_context.savedLibrary, &SavedLibrary::libraryChanged, this, refreshFollow);
    refreshFollow();
    connect(filterGroup, &QButtonGroup::idClicked, this,
            [this](int id) { rebuildDiscography(id); });

    QMenu *menu = new QMenu(moreButton);
    // Artists carry no Spotify id here, so there is no real link to copy.
    QAction *copy = menu->addAction(QStringLiteral("Copy artist link"));
    copy->setEnabled(false);
    QAction *radio = menu->addAction(QStringLiteral("Start artist radio"));
    connect(radio, &QAction::triggered, this, [this] {
        m_context.playerController.startRadioForArtist(m_artist.name);
    });
    moreButton->setMenu(menu);
    moreButton->setPopupMode(QToolButton::InstantPopup);

    rebuildDiscography(0);
}

void ArtistPage::rebuildDiscography(int filter)
{
    if (!m_grid)
        return;
    while (QLayoutItem *item = m_grid->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
        delete item;
    }



    QVector<AlbumInfo> albums;
    QHash<QString, int> indexByTitle;
    for (const Track &track : std::as_const(m_artistTracks)) {
        if (track.album.isEmpty())
            continue;
        int index = indexByTitle.value(track.album, -1);
        if (index < 0) {
            AlbumInfo album;
            album.title = track.album;
            album.artist = track.artist;
            album.year = track.year > 0 ? track.year : 0;
            album.color1 = track.color1;
            album.color2 = track.color2;
            albums.append(album);
            index = albums.size() - 1;
            indexByTitle.insert(track.album, index);
        }
        albums[index].tracks.append(track);
    }
    QVector<CardData> cards;
    for (const AlbumInfo &album : albums) {
        CardData card = albumCard(album);
        if (filter == 2 && !album.tracks.isEmpty())
            card.subtitle = album.year > 0 ? QStringLiteral("Single • %1").arg(album.year)
                                           : QStringLiteral("Single");
        else if (album.year <= 0)
            card.subtitle = album.artist;
        cards.append(card);
    }

    if (cards.isEmpty()) {
        auto *empty = new QLabel(QStringLiteral("No releases yet."), m_gridContainer);
        empty->setObjectName(QStringLiteral("MutedLabel"));
        m_grid->addWidget(empty, 0, 0);
        return;
    }

    for (int i = 0; i < cards.size(); ++i) {
        const CardData data = cards.at(i);
        const QVector<Track> releaseTracks = albums.at(i).tracks;
        auto *card = new MediaCardWidget(m_context, m_gridContainer);
        card->setData(data);
        connect(card, &MediaCardWidget::activated, this, [this, data] { openCard(m_context, data); });
        connect(card, &MediaCardWidget::playRequested, this, [this, releaseTracks] {
            if (!releaseTracks.isEmpty())
                m_context.playerController.playTrack(releaseTracks.first(), releaseTracks);
        });
        m_grid->addWidget(card, i / 4, i % 4);
    }
    for (int column = 0; column < 4; ++column)
        m_grid->setColumnStretch(column, 1);
}

void ArtistPage::showBioDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(m_artist.name);
    dialog.resize(620, 380);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(12);

    auto *title = new QLabel(m_artist.name, &dialog);
    title->setFont(Theme::font(28, QFont::Black));
    QStringList subtitleParts;
    if (m_artist.verified)
        subtitleParts.append(QStringLiteral("Verified Artist"));
    if (m_artist.monthlyListeners > 0)
        subtitleParts.append(
            QStringLiteral("%1 monthly listeners")
                .arg(QLocale(QLocale::English).toString(m_artist.monthlyListeners)));
    auto *subtitle = new QLabel(subtitleParts.join(QStringLiteral(" • ")), &dialog);
    subtitle->setObjectName(QStringLiteral("MutedLabel"));
    subtitle->setVisible(!subtitleParts.isEmpty());
    auto *bio = new QLabel(m_artist.bio, &dialog);
    bio->setWordWrap(true);
    bio->setFont(Theme::font(14));
    auto *close = new QPushButton(QStringLiteral("Close"), &dialog);
    close->setObjectName(QStringLiteral("OutlinePill"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);

    layout->addWidget(title);
    layout->addWidget(subtitle);
    layout->addSpacing(6);
    layout->addWidget(bio, 1);
    layout->addWidget(close, 0, Qt::AlignRight);
    dialog.exec();
}
