#include "PodcastsPage.h"

#include "AppContext.h"
#include "Backend.h"
#include "PlayerController.h"
#include "PodcastClient.h"
#include "Theme.h"

#include <QCheckBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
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
    root->setContentsMargins(24, 16, 24, 16);
    root->setSpacing(12);

    auto *title = new QLabel(tr("Podcasts"), this);
    title->setObjectName(QStringLiteral("SectionTitle"));
    root->addWidget(title);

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
    root->addLayout(subscribeRow);

    auto *subscriptionsTitle = new QLabel(tr("Subscriptions"), this);
    subscriptionsTitle->setObjectName(QStringLiteral("MutedLabel"));
    root->addWidget(subscriptionsTitle);
    m_subscriptionsList = new QListWidget(this);
    m_subscriptionsList->setFixedHeight(110);
    root->addWidget(m_subscriptionsList);

    auto *subscriptionActions = new QHBoxLayout;
    m_autoDownloadBox = new QCheckBox(tr("Automatically download new episodes"), this);
    subscriptionActions->addWidget(m_autoDownloadBox);
    subscriptionActions->addStretch(1);
    auto *removeButton = new QPushButton(tr("Unsubscribe"), this);
    removeButton->setObjectName(QStringLiteral("OutlinePill"));
    removeButton->setCursor(Qt::PointingHandCursor);
    subscriptionActions->addWidget(removeButton);
    root->addLayout(subscriptionActions);

    auto *episodesTitle = new QLabel(tr("Episodes"), this);
    episodesTitle->setObjectName(QStringLiteral("MutedLabel"));
    root->addWidget(episodesTitle);
    m_episodesList = new QListWidget(this);
    root->addWidget(m_episodesList, 1);

    auto *episodeActions = new QHBoxLayout;
    auto *downloadButton = new QPushButton(tr("Download selected episode"), this);
    downloadButton->setObjectName(QStringLiteral("OutlinePill"));
    downloadButton->setCursor(Qt::PointingHandCursor);
    episodeActions->addWidget(downloadButton);
    episodeActions->addStretch(1);
    root->addLayout(episodeActions);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("MutedLabel"));
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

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
    for (const moodify::PodcastEpisode &episode : m_currentEpisodes) {
        const QString subtitle = episodeSubtitle(episode);
        auto *item = new QListWidgetItem(
            subtitle.isEmpty() ? episode.title
                               : QStringLiteral("%1\n%2").arg(episode.title, subtitle),
            m_episodesList);
        item->setData(Qt::UserRole, episode.guid);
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
    m_context.playerController.playTrackAtPosition(episodeTrack(episode), queue, episode.resumeMs);
    m_statusLabel->setText(tr("Playing: %1").arg(episode.title));
}
