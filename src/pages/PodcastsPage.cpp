#include "PodcastsPage.h"

#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "PlayerController.h"
#include "PodcastClient.h"
#include "Theme.h"
#include "TrackTableModel.h"
#include "TrackTableView.h"

#include <QCheckBox>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QIcon>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

using namespace moodify;

namespace {

QString currentItemData(const QListWidget *list)
{
    const QListWidgetItem *item = list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

// Pseudo-track carrying a subscription's cover, for fetching/rendering
// its artwork through the same cache the playlist rows use.
Track subscriptionCoverTrack(const moodify::PodcastSubscription &sub)
{
    Track track;
    track.title = sub.title.isEmpty() ? sub.feedUrl : sub.title;
    track.artist = track.title;
    track.album = QStringLiteral("Podcasts");
    track.artworkUrl = sub.artworkUrl;
    ensureDisplayData(track);
    return track;
}

QString selectedEpisodeGuid(const TrackTableView *view)
{
    if (!view)
        return {};
    const QModelIndex index = view->currentIndex();
    if (!index.isValid() || !view->trackModel())
        return {};
    const int row = index.row();
    if (row < 0 || row >= view->trackModel()->tracks().size())
        return {};
    return view->trackModel()->trackAt(row).id;
}

} // namespace

PodcastsPage::PodcastsPage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Scrollable column of cards, like Profile/Settings: bare widgets on
    // the blurred backdrop washed the muted labels out to unreadability.
    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget(scroll);
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(24, 16, 24, 24);
    column->setSpacing(16);
    scroll->setWidget(content);
    root->addWidget(scroll);

    auto *title = new QLabel(tr("Podcasts"), this);
    title->setObjectName(QStringLiteral("SectionTitle"));
    column->addWidget(title);

    auto *subscribeRow = new QHBoxLayout;
    m_urlEdit = new QLineEdit(this);
    m_urlEdit->setPlaceholderText(tr("Paste an RSS feed URL…"));
    m_urlEdit->setClearButtonEnabled(true);
    subscribeRow->addWidget(m_urlEdit, 1);
    auto *subscribeButton = new QPushButton(tr("Subscribe"), this);
    subscribeButton->setObjectName(QStringLiteral("OutlinePill"));
    subscribeButton->setCursor(Qt::PointingHandCursor);
    subscribeRow->addWidget(subscribeButton);
    auto *refreshButton = new QPushButton(tr("Refresh"), this);
    refreshButton->setObjectName(QStringLiteral("OutlinePill"));
    refreshButton->setCursor(Qt::PointingHandCursor);
    subscribeRow->addWidget(refreshButton);
    column->addLayout(subscribeRow);

    auto *subsCard = new QFrame(content);
    subsCard->setObjectName(QStringLiteral("Card"));
    auto *subsLayout = new QVBoxLayout(subsCard);
    subsLayout->setContentsMargins(16, 14, 16, 14);
    subsLayout->setSpacing(10);
    auto *subscriptionsTitle = new QLabel(tr("Subscriptions"), subsCard);
    subscriptionsTitle->setObjectName(QStringLiteral("MutedLabel"));
    subsLayout->addWidget(subscriptionsTitle);
    m_subscriptionsList = new QListWidget(subsCard);
    m_subscriptionsList->setMinimumHeight(52);
    m_subscriptionsList->setIconSize(QSize(40, 40));
    m_subscriptionsList->setAlternatingRowColors(true);
    subsLayout->addWidget(m_subscriptionsList);
    m_subscriptionsEmpty = new QLabel(
        tr("No podcasts yet. Paste a podcast's RSS feed address above and press Subscribe."), subsCard);
    m_subscriptionsEmpty->setObjectName(QStringLiteral("SmallMuted"));
    m_subscriptionsEmpty->setWordWrap(true);
    subsLayout->addWidget(m_subscriptionsEmpty);
    auto *subscriptionActions = new QHBoxLayout;
    m_autoDownloadBox = new QCheckBox(tr("Automatically download new episodes"), subsCard);
    subscriptionActions->addWidget(m_autoDownloadBox);
    subscriptionActions->addStretch(1);
    auto *removeButton = new QPushButton(tr("Unsubscribe"), subsCard);
    removeButton->setObjectName(QStringLiteral("OutlinePill"));
    removeButton->setCursor(Qt::PointingHandCursor);
    subscriptionActions->addWidget(removeButton);
    m_removeButton = removeButton;
    subsLayout->addLayout(subscriptionActions);
    column->addWidget(subsCard);

    auto *episodesCard = new QFrame(content);
    m_episodesCard = episodesCard;
    episodesCard->setObjectName(QStringLiteral("Card"));
    auto *episodesLayout = new QVBoxLayout(episodesCard);
    episodesLayout->setContentsMargins(16, 14, 16, 14);
    episodesLayout->setSpacing(10);
    m_episodesTitle = new QLabel(tr("Episodes"), episodesCard);
    m_episodesTitle->setObjectName(QStringLiteral("MutedLabel"));
    episodesLayout->addWidget(m_episodesTitle);
    // Same compact track table as playlist pages: cover thumbnails,
    // title/show, episode date, duration, hover/selection styling.
    m_episodesView = new TrackTableView(m_context, episodesCard);
    m_episodesView->setMinimumHeight(220);
    episodesLayout->addWidget(m_episodesView, 1);
    auto *episodeActions = new QHBoxLayout;
    auto *downloadButton = new QPushButton(tr("Download selected episode"), episodesCard);
    downloadButton->setObjectName(QStringLiteral("OutlinePill"));
    downloadButton->setCursor(Qt::PointingHandCursor);
    episodeActions->addWidget(downloadButton);
    episodeActions->addStretch(1);
    episodesLayout->addLayout(episodeActions);
    m_statusLabel = new QLabel(episodesCard);
    m_statusLabel->setObjectName(QStringLiteral("MutedLabel"));
    m_statusLabel->setWordWrap(true);
    episodesLayout->addWidget(m_statusLabel);
    column->addWidget(episodesCard, 1);
    m_emptyFiller = new QSpacerItem(0, 0, QSizePolicy::Minimum, QSizePolicy::Fixed);
    column->addSpacerItem(m_emptyFiller);

    connect(subscribeButton, &QPushButton::clicked, this, [this] {
        const QString url = m_urlEdit->text().trimmed();
        if (url.isEmpty())
            return;
        m_episodesCard->show(); // the status line lives in this card
        m_emptyFiller->changeSize(0, 0, QSizePolicy::Minimum, QSizePolicy::Fixed);
        m_statusLabel->setText(tr("Loading feed…"));
        m_context.backend.podcasts()->subscribe(url);
    });
    connect(m_urlEdit, &QLineEdit::returnPressed, subscribeButton, &QPushButton::click);
    connect(refreshButton, &QPushButton::clicked, this, [this] {
        m_statusLabel->setText(tr("Refreshing feeds…"));
        m_context.backend.podcasts()->refreshAll();
    });
    connect(m_subscriptionsList, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem *, QListWidgetItem *) { reloadEpisodes(); });
    connect(removeButton, &QPushButton::clicked, this, [this] {
        const QString feedUrl = currentItemData(m_subscriptionsList);
        if (feedUrl.isEmpty())
            return;
        m_context.localLibrary.removePodcastSubscription(feedUrl);
        reloadSubscriptions();
    });
    connect(m_autoDownloadBox, &QCheckBox::toggled, this, [this](bool on) {
        const QString feedUrl = currentItemData(m_subscriptionsList);
        if (!feedUrl.isEmpty())
            m_context.localLibrary.setPodcastAutoDownload(feedUrl, on);
    });
    connect(downloadButton, &QPushButton::clicked, this, [this] {
        const QString guid = selectedEpisodeGuid(m_episodesView);
        for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
            if (episode.guid == guid) {
                m_context.backend.podcasts()->downloadEpisode(episode);
                m_statusLabel->setText(tr("Downloading episode…"));
                break;
            }
        }
    });
    connect(m_episodesView, &TrackTableView::trackActivated, this,
            [this](const Track &track) {
                for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
                    if (episode.guid == track.id) {
                        playEpisode(episode);
                        break;
                    }
                }
            });

    // Subscription covers arrive asynchronously; swap the placeholder
    // icons for the real artwork as each feed image lands.
    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (!m_subscriptionsList)
                    return;
                for (int i = 0; i < m_subscriptionsList->count(); ++i) {
                    QListWidgetItem *item = m_subscriptionsList->item(i);
                    if (item->data(Qt::UserRole + 1).toString() != key)
                        continue;
                    const QString feedUrl = item->data(Qt::UserRole).toString();
                    for (const moodify::PodcastSubscription &sub :
                         m_context.localLibrary.podcastSubscriptions()) {
                        if (sub.feedUrl == feedUrl) {
                            item->setIcon(QIcon(Theme::coverFor(subscriptionCoverTrack(sub), 40)));
                            break;
                        }
                    }
                }
            });

    PodcastClient *client = m_context.backend.podcasts();
    connect(client, &PodcastClient::subscriptionsChanged, this, [this] {
        reloadSubscriptions();
        reloadEpisodes();
        m_statusLabel->setText(tr("Feeds updated"));
    });
    connect(client, &PodcastClient::feedLoadFailed, this,
            [this](const QString &, const QString &error) {
                m_statusLabel->setText(tr("Feed failed: %1").arg(error));
            });
    connect(client, &PodcastClient::episodeDownloaded, this, [this](const QString &, const QString &) {
        reloadEpisodes();
        m_statusLabel->setText(tr("Episode downloaded"));
    });
    connect(client, &PodcastClient::episodeDownloadFailed, this,
            [this](const QString &, const QString &, const QString &error) {
                m_statusLabel->setText(tr("Episode download failed: %1").arg(error));
            });

    // Per-episode resume: position ticks are saved debounced while an
    // episode plays, and flushed when playback moves to another track.
    m_resumeTimer = new QTimer(this);
    m_resumeTimer->setSingleShot(true);
    m_resumeTimer->setInterval(5000);
    connect(m_resumeTimer, &QTimer::timeout, this, [this] { saveEpisodeProgress(); });
    connect(&m_context.playerController, &PlayerController::positionMillisecondsChanged, this,
            [this](int positionMs, int) {
                if (m_currentGuid.isEmpty())
                    return;
                m_lastPositionMs = positionMs;
                m_resumeTimer->start();
            });
    connect(&m_context.playerController, &PlayerController::trackChanged, this,
            [this](const Track &track) {
                if (!m_currentGuid.isEmpty() && !episodeForTrack(track)) {
                    saveEpisodeProgress();
                    m_currentGuid.clear();
                    m_currentFeedUrl.clear();
                    m_lastPositionMs = 0;
                    reloadEpisodes();
                }
            });

    reloadSubscriptions();
}

void PodcastsPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!m_refreshedOnShow) {
        m_refreshedOnShow = true;
        m_context.backend.podcasts()->refreshAll();
    }
    reloadSubscriptions();
    reloadEpisodes();
}

void PodcastsPage::reloadSubscriptions()
{
    const QString selected = currentItemData(m_subscriptionsList);
    m_subscriptionsList->clear();
    for (const moodify::PodcastSubscription &sub : m_context.localLibrary.podcastSubscriptions()) {
        auto *item = new QListWidgetItem(
            sub.title.isEmpty() ? sub.feedUrl : sub.title, m_subscriptionsList);
        const Track coverTrack = subscriptionCoverTrack(sub);
        item->setIcon(QIcon(Theme::coverFor(coverTrack, 40)));
        item->setData(Qt::UserRole, sub.feedUrl);
        item->setData(Qt::UserRole + 1, ArtworkCache::keyFor(coverTrack));
        item->setSizeHint(QSize(0, 52));
        if (sub.feedUrl == selected)
            m_subscriptionsList->setCurrentItem(item);
    }
    if (m_subscriptionsList->currentItem() == nullptr && m_subscriptionsList->count() > 0)
        m_subscriptionsList->setCurrentRow(0);
    // Grow with the subscription count instead of a fixed tall box with
    // mostly empty space under a single feed.
    m_subscriptionsList->setFixedHeight(
        qBound(56, m_subscriptionsList->count() * 54 + 4, 240));
    const bool none = m_subscriptionsList->count() == 0;
    m_subscriptionsList->setVisible(!none);
    m_subscriptionsEmpty->setVisible(none);
    m_autoDownloadBox->setVisible(!none);
    m_removeButton->setVisible(!none);
    m_episodesCard->setVisible(!none);
    m_emptyFiller->changeSize(0, 0, QSizePolicy::Minimum,
                              none ? QSizePolicy::Expanding : QSizePolicy::Fixed);
    m_emptyFiller->invalidate();
    reloadEpisodes();
}

void PodcastsPage::reloadEpisodes()
{
    // Remember the selection (playing episode first) across the model
    // reset below, so refreshes don't lose the user's place.
    const QString selectedGuid = selectedEpisodeGuid(m_episodesView);
    m_currentEpisodes.clear();
    const QString feedUrl = currentItemData(m_subscriptionsList);
    m_autoDownloadBox->setEnabled(!feedUrl.isEmpty());
    if (feedUrl.isEmpty()) {
        if (m_episodesView)
            m_episodesView->setTracks({});
        return;
    }
    for (const moodify::PodcastSubscription &sub : m_context.localLibrary.podcastSubscriptions()) {
        if (sub.feedUrl == feedUrl) {
            m_autoDownloadBox->setChecked(sub.autoDownload);
            break;
        }
    }
    m_currentEpisodes = m_context.localLibrary.podcastEpisodes(feedUrl);
    // Show the newest 200 only: feeds like daily shows accumulate
    // thousands of episodes, and materializing all of them made
    // opening a subscription sluggish.
    constexpr int kMaxShownEpisodes = 200;
    const int shown = qMin(kMaxShownEpisodes, m_currentEpisodes.size());
    if (m_episodesTitle) {
        const int total = int(m_currentEpisodes.size());
        const QString text = total == 0 ? tr("Episodes")
            : total > shown ? tr("Episodes (%1, showing the latest %2)").arg(total).arg(shown)
                            : tr("Episodes (%1)").arg(total);
        m_episodesTitle->setText(text);
    }
    QVector<Track> tracks;
    tracks.reserve(shown);
    for (int i = 0; i < shown; ++i)
        tracks.append(episodeTrack(m_currentEpisodes.at(i)));
    m_episodesView->setTracks(tracks);

    const QString restoreGuid =
        !m_currentGuid.isEmpty() ? m_currentGuid : selectedGuid;
    if (!restoreGuid.isEmpty() && m_episodesView->trackModel()) {
        const QVector<Track> &modelTracks = m_episodesView->trackModel()->tracks();
        for (int row = 0; row < modelTracks.size(); ++row) {
            if (modelTracks.at(row).id == restoreGuid) {
                const QModelIndex index = m_episodesView->trackModel()->index(row, 0);
                m_episodesView->setCurrentIndex(index);
                if (!m_currentGuid.isEmpty())
                    m_episodesView->scrollTo(index, QAbstractItemView::EnsureVisible);
                break;
            }
        }
    }
}

QString PodcastsPage::episodeShowTitle(const moodify::PodcastEpisode &episode) const
{
    for (const moodify::PodcastSubscription &sub : m_context.localLibrary.podcastSubscriptions()) {
        if (sub.feedUrl == episode.feedUrl && !sub.title.isEmpty())
            return sub.title;
    }
    return QStringLiteral("Podcast");
}

Track PodcastsPage::episodeTrack(const moodify::PodcastEpisode &episode) const
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = episode.guid;
    track.title = episode.title;
    track.artist = episodeShowTitle(episode);
    track.album = track.artist;
    track.durationSec = episode.durationSec;
    if (episode.publishedAt > 0) {
        // Shown in the table's date column: the episode's publish date.
        track.dateAdded = QLocale::system().toString(
            QDateTime::fromSecsSinceEpoch(episode.publishedAt).date(), QLocale::ShortFormat);
    }
    track.localFile = !episode.localFile.isEmpty() ? episode.localFile : episode.audioUrl;
    for (const moodify::PodcastSubscription &sub : m_context.localLibrary.podcastSubscriptions()) {
        if (sub.feedUrl == episode.feedUrl) {
            track.artworkUrl = sub.artworkUrl;
            break;
        }
    }
    ensureDisplayData(track);
    return track;
}

const moodify::PodcastEpisode *PodcastsPage::episodeForTrack(const Track &track) const
{
    for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
        if (track.id == episode.guid
            || (!track.localFile.isEmpty()
                && (track.localFile == episode.localFile || track.localFile == episode.audioUrl)))
            return &episode;
    }
    return nullptr;
}

void PodcastsPage::saveEpisodeProgress()
{
    if (m_currentGuid.isEmpty() || m_currentFeedUrl.isEmpty())
        return;
    bool finished = false;
    for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
        if (episode.guid == m_currentGuid && episode.durationSec > 0)
            finished = m_lastPositionMs >= (episode.durationSec * 1000 - 15000);
    }
    m_context.localLibrary.setEpisodeResume(m_currentFeedUrl, m_currentGuid, m_lastPositionMs,
                                            finished);
}

void PodcastsPage::playEpisode(const moodify::PodcastEpisode &episode)
{
    QVector<Track> queue;
    queue.reserve(m_currentEpisodes.size());
    for (const moodify::PodcastEpisode &entry : m_currentEpisodes)
        queue.append(episodeTrack(entry));
    m_currentFeedUrl = episode.feedUrl;
    m_currentGuid = episode.guid;
    m_lastPositionMs = episode.resumeMs;
    reloadEpisodes(); // move the playing marker onto this episode
    m_context.playerController.playTrackAtPosition(episodeTrack(episode), queue, episode.resumeMs);
    m_statusLabel->setText(tr("Playing: %1").arg(episode.title));
}
