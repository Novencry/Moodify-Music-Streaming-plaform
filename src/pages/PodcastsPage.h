#pragma once

#include "LocalLibrary.h"

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpacerItem;
class QTimer;
class TrackTableView;

namespace moodify {
struct AppContext;
}

// Podcast subscriptions (RSS): subscribe by feed URL, browse episodes,
// play with per-episode resume positions, optionally auto-download new
// episodes. Data lives in LocalLibrary (podcast_* tables); fetching and
// downloading are PodcastClient's job.
class PodcastsPage : public QWidget
{
    Q_OBJECT
public:
    explicit PodcastsPage(moodify::AppContext &context, QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void reloadSubscriptions();
    void reloadEpisodes();
    void playEpisode(const moodify::PodcastEpisode &episode);
    Track episodeTrack(const moodify::PodcastEpisode &episode) const;
    QString episodeShowTitle(const moodify::PodcastEpisode &episode) const;
    const moodify::PodcastEpisode *episodeForTrack(const Track &track) const;
    void saveEpisodeProgress();

    moodify::AppContext &m_context;
    QLineEdit *m_urlEdit = nullptr;
    QListWidget *m_subscriptionsList = nullptr;
    // Episodes render as track-table rows (cover thumb, title/show,
    // date, duration) — the same compact list as playlist pages.
    TrackTableView *m_episodesView = nullptr;
    QCheckBox *m_autoDownloadBox = nullptr;
    QLabel *m_episodesTitle = nullptr;
    QLabel *m_subscriptionsEmpty = nullptr;
    QWidget *m_removeButton = nullptr;
    QWidget *m_episodesCard = nullptr;
    QSpacerItem *m_emptyFiller = nullptr; // takes the episodes card's height while it is hidden
    QLabel *m_statusLabel = nullptr;
    QTimer *m_resumeTimer = nullptr;
    QVector<moodify::PodcastEpisode> m_currentEpisodes;
    QString m_currentFeedUrl;
    QString m_currentGuid;
    int m_lastPositionMs = 0;
    bool m_refreshedOnShow = false;
};
