#include "PodcastsPage.h"

#include "AppContext.h"
#include "Backend.h"
#include "PlayerController.h"
#include "PodcastClient.h"
#include "Theme.h"

#include <QCheckBox>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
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

QString episodeSubtitle(const moodify::PodcastEpisode &episode)
{
    QStringList parts;
    if (episode.publishedAt > 0) {
        parts.append(QLocale::system().toString(
            QDateTime::fromSecsSinceEpoch(episode.publishedAt), QLocale::ShortFormat));
    }
    if (episode.durationSec > 0)
        parts.append(formatDuration(episode.durationSec));
    if (!episode.localFile.isEmpty())
        parts.append(QStringLiteral("Downloaded"));
    if (episode.finished)
        parts.append(QStringLiteral("Played"));
    else if (episode.resumeMs > 1000)
        parts.append(QStringLiteral("Resume at %1").arg(formatDuration(episode.resumeMs / 1000)));
    return parts.join(QStringLiteral(" • "));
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
    m_subscriptionsList->setAlternatingRowColors(true);
    subsLayout->addWidget(m_subscriptionsList);
    auto *subscriptionActions = new QHBoxLayout;
    m_autoDownloadBox = new QCheckBox(tr("Automatically download new episodes"), subsCard);
    subscriptionActions->addWidget(m_autoDownloadBox);
    subscriptionActions->addStretch(1);
    auto *removeButton = new QPushButton(tr("Unsubscribe"), subsCard);
    removeButton->setObjectName(QStringLiteral("OutlinePill"));
    removeButton->setCursor(Qt::PointingHandCursor);
    subscriptionActions->addWidget(removeButton);
    subsLayout->addLayout(subscriptionActions);
    column->addWidget(subsCard);

    auto *episodesCard = new QFrame(content);
    episodesCard->setObjectName(QStringLiteral("Card"));
    auto *episodesLayout = new QVBoxLayout(episodesCard);
    episodesLayout->setContentsMargins(16, 14, 16, 14);
    episodesLayout->setSpacing(10);
    m_episodesTitle = new QLabel(tr("Episodes"), episodesCard);
    m_episodesTitle->setObjectName(QStringLiteral("MutedLabel"));
    episodesLayout->addWidget(m_episodesTitle);
    m_episodesList = new QListWidget(episodesCard);
    m_episodesList->setMinimumHeight(220);
    m_episodesList->setAlternatingRowColors(true);
    episodesLayout->addWidget(m_episodesList, 1);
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

    connect(subscribeButton, &QPushButton::clicked, this, [this] {
        const QString url = m_urlEdit->text().trimmed();
        if (url.isEmpty())
            return;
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
        const QString guid = currentItemData(m_episodesList);
        for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
            if (episode.guid == guid) {
                m_context.backend.podcasts()->downloadEpisode(episode);
                m_statusLabel->setText(tr("Downloading episode…"));
                break;
            }
        }
    });
    connect(m_episodesList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) {
                const QString guid = item->data(Qt::UserRole).toString();
                for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
                    if (episode.guid == guid) {
                        playEpisode(episode);
                        break;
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
        item->setData(Qt::UserRole, sub.feedUrl);
        if (sub.feedUrl == selected)
            m_subscriptionsList->setCurrentItem(item);
    }
    if (m_subscriptionsList->currentItem() == nullptr && m_subscriptionsList->count() > 0)
        m_subscriptionsList->setCurrentRow(0);
    // Grow with the subscription count instead of a fixed tall box with
    // mostly empty space under a single feed.
    m_subscriptionsList->setFixedHeight(
        qBound(36, m_subscriptionsList->count() * 38 + 4, 200));
    reloadEpisodes();
}

void PodcastsPage::reloadEpisodes()
{
    m_episodesList->clear();
    m_currentEpisodes.clear();
    const QString feedUrl = currentItemData(m_subscriptionsList);
    m_autoDownloadBox->setEnabled(!feedUrl.isEmpty());
    if (feedUrl.isEmpty())
        return;
    for (const moodify::PodcastSubscription &sub : m_context.localLibrary.podcastSubscriptions()) {
        if (sub.feedUrl == feedUrl) {
            m_autoDownloadBox->setChecked(sub.autoDownload);
            break;
        }
    }
    m_currentEpisodes = m_context.localLibrary.podcastEpisodes(feedUrl);
    if (m_episodesTitle) {
        m_episodesTitle->setText(m_currentEpisodes.isEmpty()
                                     ? tr("Episodes")
                                     : tr("Episodes (%1)").arg(m_currentEpisodes.size()));
    }
    // Show the newest 200 only: feeds like daily shows accumulate
    // thousands of episodes, and materializing all of them as widgets
    // made opening a subscription sluggish.
    constexpr int kMaxShownEpisodes = 200;
    int shown = 0;
    for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
        if (shown >= kMaxShownEpisodes)
            break;
        const QString subtitle = episodeSubtitle(episode);
        const QString titleText = episode.guid == m_currentGuid
            ? QStringLiteral("▶ ") + episode.title
            : episode.title;
        auto *item = new QListWidgetItem(
            subtitle.isEmpty() ? titleText
                               : QStringLiteral("%1\n%2").arg(titleText, subtitle),
            m_episodesList);
        item->setData(Qt::UserRole, episode.guid);
        item->setSizeHint(QSize(0, 54));
        ++shown;
    }
    if (m_currentEpisodes.size() > kMaxShownEpisodes) {
        auto *more = new QListWidgetItem(
            tr("Showing the latest %1 of %2 episodes").arg(kMaxShownEpisodes).arg(m_currentEpisodes.size()),
            m_episodesList);
        more->setFlags(Qt::NoItemFlags);
        more->setSizeHint(QSize(0, 36));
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
