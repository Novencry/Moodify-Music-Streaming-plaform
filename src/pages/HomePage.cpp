#include "HomePage.h"

#include "AiClient.h"
#include "AppContext.h"
#include "CardActions.h"
#include "CardFactory.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "LocalLibrary.h"
#include "NotificationService.h"
#include "PersonalMixes.h"
#include "PromptPlaylist.h"
#include "RecommendationClient.h"
#include "PlayerController.h"
#include "QuickPickCard.h"
#include "ReleaseRadar.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "Theme.h"
#include "TrackRegistry.h"

#include <algorithm>
#include <climits>

#include <QButtonGroup>
#include <QDateTime>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStyle>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>

namespace {
constexpr int kContentSideMargins = 48;

// Gathers every input the personalization builders need from the live
// services (stats windows, history, library, catalog, taste prefs).
moodify::PersonalizationInputs gatherPersonalizationInputs(moodify::AppContext &context)
{
    moodify::PersonalizationInputs inputs;
    inputs.nowSecs = QDateTime::currentDateTime().toSecsSinceEpoch();

    moodify::ListeningStats *stats = context.playerController.listeningStats();
    if (stats) {
        inputs.topTracksAllTime = stats->topTracks(200, 0);
        inputs.topTracks30d = stats->topTracks(100, inputs.nowSecs - 30 * 86400);
        inputs.topArtists30d = stats->topArtists(20, inputs.nowSecs - 30 * 86400);
    }
    inputs.history = context.playerController.playHistory();

    inputs.libraryTracks = context.localLibrary.likedTracks();
    for (const moodify::LocalPlaylist &playlist : context.localLibrary.playlists()) {
        if (inputs.libraryTracks.size() >= 400)
            break;
        for (const Track &track : context.localLibrary.tracks(playlist.id)) {
            if (inputs.libraryTracks.size() >= 400)
                break;
            inputs.libraryTracks.append(track);
        }
    }
    inputs.catalogTracks = context.sampleData.tracks();

    moodify::LocalLibrary &library = context.localLibrary;
    const auto keySet = [&library](moodify::TasteFeedbackKind kind) {
        const QStringList keys = library.tasteFeedbackKeys(kind);
        return QSet<QString>(keys.begin(), keys.end());
    };
    inputs.prefs.hiddenTrackKeys = keySet(moodify::TasteFeedbackKind::Hide);
    inputs.prefs.dislikedTrackKeys = keySet(moodify::TasteFeedbackKind::Dislike);
    inputs.prefs.bannedArtistKeys = keySet(moodify::TasteFeedbackKind::BanArtist);
    for (const Track &liked : library.likedTracks())
        inputs.prefs.likedTrackKeys.insert(trackKey(liked));
    inputs.prefs.offlineOnly =
        QSettings().value(QStringLiteral("moodify/offlineOnly"), false).toBool();

    if (stats) {
        QVector<Track> pool = inputs.history;
        for (const moodify::TopTrack &entry : inputs.topTracksAllTime)
            pool.append(entry.track);
        pool += inputs.libraryTracks;
        pool += inputs.catalogTracks;
        const QVector<int> bonuses = stats->scoringBonuses(pool);
        for (int i = 0; i < pool.size() && i < bonuses.size(); ++i) {
            if (bonuses.at(i) != 0)
                inputs.prefs.bonusByKey.insert(trackKey(pool.at(i)), bonuses.at(i));
        }
    }
    return inputs;
}
} // namespace

HomePage::HomePage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *filterBar = new QWidget(this);
    auto *filterLayout = new QHBoxLayout(filterBar);
    filterLayout->setContentsMargins(24, 12, 24, 12);
    filterLayout->setSpacing(8);
    auto makeChip = [this](const QString &text) {
        auto *chip = new QPushButton(text, this);
        chip->setProperty("chip", true);
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFixedHeight(30);
        return chip;
    };
    m_allButton = makeChip(QStringLiteral("All"));
    m_musicButton = makeChip(QStringLiteral("Music"));
    m_podcastsButton = makeChip(QStringLiteral("Podcasts"));
    m_allButton->setChecked(true);
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(m_allButton, 0);
    group->addButton(m_musicButton, 1);
    group->addButton(m_podcastsButton, 2);
    filterLayout->addWidget(m_allButton);
    filterLayout->addWidget(m_musicButton);
    filterLayout->addWidget(m_podcastsButton);
    filterLayout->addStretch(1);

    // Dedicated entry points for the two AI-ish features: prompt player
    // (scrolls to and focuses the prompt input) and DJ announcements
    // (direct toggle, mirrored in Settings -> Playback).
    m_promptButton = new QPushButton(tr("Prompt player"), filterBar);
    m_promptButton->setObjectName(QStringLiteral("OutlinePill"));
    m_promptButton->setIcon(Theme::icon(QStringLiteral("sparkles"), Theme::green(), 16));
    m_promptButton->setCursor(Qt::PointingHandCursor);
    m_promptButton->setAccessibleName(QStringLiteral("Prompt player"));
    m_promptButton->setToolTip(tr("Describe a vibe and play a matching queue"));
    filterLayout->addWidget(m_promptButton);
    connect(m_promptButton, &QPushButton::clicked, this, [this] { focusPromptSection(); });

    m_djButton = new QPushButton(tr("DJ"), filterBar);
    m_djButton->setObjectName(QStringLiteral("OutlinePill"));
    m_djButton->setIcon(Theme::icon(QStringLiteral("mic"), Theme::green(), 16));
    m_djButton->setCursor(Qt::PointingHandCursor);
    m_djButton->setCheckable(true);
    m_djButton->setAccessibleName(QStringLiteral("DJ announcements"));
    m_djButton->setToolTip(tr("DJ intro lines between tracks"));
    m_djButton->setChecked(
        QSettings().value(QStringLiteral("moodify/settings/djAnnouncements"), false).toBool());
    filterLayout->addWidget(m_djButton);
    connect(m_djButton, &QPushButton::toggled, this, [](bool on) {
        QSettings().setValue(QStringLiteral("moodify/settings/djAnnouncements"), on);
        QSettings().sync();
    });

    root->addWidget(filterBar);

    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        applyFilter(id == 0 ? QStringLiteral("All")
                            : id == 1 ? QStringLiteral("Music")
                                      : QStringLiteral("Podcasts"));
    });

    auto *scroll = new QScrollArea(this);
    m_scroll = scroll;
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    m_content = content;
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(kContentSideMargins / 2, 8, kContentSideMargins / 2, 24);
    contentLayout->setSpacing(26);

    // Home shows only real data: shuffled Quick Picks (recent + chart),
    // the user's recent listening, and the live Top 50 chart.
    // Personalized rows lead: what to play next for *you* first, then
    // recent listening, quick picks, smart playlists, the chart, and
    // finally the prompt input (also reachable via the top-bar button).
    contentLayout->addWidget(
        makePersonalizedRow(QStringLiteral("Made for you"), &m_mixesSection, &m_mixesRow));
    contentLayout->addWidget(makeReleaseRadarRow());
    contentLayout->addWidget(makeLiveRecentRow());
    contentLayout->addWidget(makeQuickPicks());
    contentLayout->addWidget(makePersonalizedRow(QStringLiteral("Smart playlists"), &m_smartSection,
                                                 &m_smartRow));
    contentLayout->addWidget(makeCountryTopRow());
    contentLayout->addWidget(makePromptRow());

    m_emptyLabel = new QLabel(content);
    m_emptyLabel->setObjectName(QStringLiteral("SmallMuted"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setContentsMargins(0, 48, 0, 0);
    contentLayout->addWidget(m_emptyLabel);

    contentLayout->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll, 1);

    // Release Radar follows both live new-release notifications and the
    // followed/saved artist sets.
    connect(m_context.backend.notifications(), &moodify::NotificationService::notificationsChanged,
            this, [this](const QList<moodify::NotificationItem> &) { refreshReleaseRadar(); });
    connect(&m_context.savedLibrary, &moodify::SavedLibrary::libraryChanged, this,
            [this] { refreshReleaseRadar(); });

    // Discover Weekly augmentation from real catalogs (Deezer radio +
    // iTunes search): merge API tracks ahead of the local build, persist
    // as the week's snapshot, and re-render from the store.
    connect(m_context.backend.recommendations(), &moodify::RecommendationClient::recommendationsReady,
            this, [this](int, const QVector<Track> &apiTracks) {
                m_discoverFetchInFlight = false;
                if (apiTracks.isEmpty())
                    return;
                m_context.trackRegistry.remember(apiTracks);
                const moodify::RadioPreferences prefs = tastePreferences();
                QVector<Track> merged;
                QSet<QString> seen;
                const auto appendEligible = [&merged, &seen, &prefs](const QVector<Track> &tracks) {
                    for (const Track &track : tracks) {
                        const QString key = trackKey(track);
                        if (!seen.contains(key) && moodify::tasteEligible(track, prefs)) {
                            seen.insert(key);
                            merged.append(track);
                        }
                    }
                };
                appendEligible(apiTracks);
                for (const moodify::SmartPlaylist &stored : m_context.localLibrary.smartPlaylists()) {
                    if (stored.kind == QLatin1String("discover-weekly"))
                        appendEligible(stored.tracks);
                }
                if (merged.size() > 30)
                    merged.resize(30);
                m_context.localLibrary.saveSmartPlaylist(
                    QStringLiteral("Discover Weekly"), QStringLiteral("discover-weekly"), QString(),
                    merged, QDateTime::currentDateTime().toSecsSinceEpoch());
                m_personalizedBuilt = false; // force re-render from the merged snapshot
                refreshPersonalizedSections();
            });
    connect(m_context.backend.recommendations(), &moodify::RecommendationClient::recommendationsFailed,
            this, [this](int, const QString &error) {
                m_discoverFetchInFlight = false;
                qInfo() << "Discover Weekly recommendations failed:" << error;
            });

    // Cloud AI (Groq, BYOK): prompt plans and Discover Weekly reranking.
    // Replies are matched by request id; anything stale, failed or
    // unconfigured falls back to the local builders in playPrompt() /
    // refreshPersonalizedSections().
    if (auto *ai = m_context.backend.ai()) {
        connect(ai, &moodify::AiClient::promptPlanReady, this,
                [this](quint64 requestId, const moodify::PromptPlan &plan) {
                    if (requestId != m_aiPromptRequestId)
                        return;
                    m_aiPromptRequestId = 0;
                    QVector<Track> tracks = moodify::buildPromptPlaylist(
                        m_pendingPrompt, m_pendingPromptInputs, plan, 30);
                    if (tracks.isEmpty()) {
                        tracks = moodify::buildPromptPlaylist(m_pendingPrompt,
                                                              m_pendingPromptInputs, 30);
                    }
                    if (tracks.isEmpty()) {
                        emit m_context.playerController.statusChanged(
                            tr("No songs matched that prompt"));
                        return;
                    }
                    m_context.playerController.playTrack(tracks.first(), tracks);
                    emit m_context.playerController.statusChanged(
                        tr("Prompt (cloud AI): %1").arg(m_pendingPrompt));
                });
        connect(ai, &moodify::AiClient::rerankReady, this,
                [this](quint64 requestId, const QVector<int> &indices) {
                    if (requestId != m_aiRerankRequestId)
                        return;
                    m_aiRerankRequestId = 0;
                    m_aiRerankInFlight = false;
                    // Order by the AI ranking of the requested snapshot,
                    // applied to whatever the stored snapshot holds now
                    // (the keyless-catalog augmentation may have merged
                    // newer tracks in while the request was in flight).
                    const QVector<Track> reranked =
                        moodify::applyAiRerank(m_pendingRerankTracks, indices);
                    QHash<QString, int> rankByKey;
                    for (int i = 0; i < reranked.size(); ++i)
                        rankByKey.insert(trackKey(reranked.at(i)), i);
                    const QVector<moodify::SmartPlaylist> stored =
                        m_context.localLibrary.smartPlaylists();
                    for (const moodify::SmartPlaylist &playlist : stored) {
                        if (playlist.kind != QLatin1String("discover-weekly"))
                            continue;
                        QVector<Track> merged = playlist.tracks;
                        std::stable_sort(merged.begin(), merged.end(),
                                         [&rankByKey](const Track &a, const Track &b) {
                                             return rankByKey.value(trackKey(a), INT_MAX)
                                                 < rankByKey.value(trackKey(b), INT_MAX);
                                         });
                        const qint64 savedAt = QDateTime::currentDateTime().toSecsSinceEpoch();
                        // Remember this snapshot was AI-reranked so the
                        // rebuild below (and later launches until the
                        // next weekly refresh) do not re-request it.
                        QSettings().setValue(QStringLiteral("moodify/ai/lastRerankGeneratedAt"),
                                             savedAt);
                        m_context.localLibrary.saveSmartPlaylist(
                            playlist.name, playlist.kind, playlist.params, merged, savedAt);
                        break;
                    }
                    m_personalizedBuilt = false; // re-render from the reranked snapshot
                    refreshPersonalizedSections();
                });
        connect(ai, &moodify::AiClient::aiRequestFailed, this,
                [this](quint64 requestId, const QString &operation, const QString &error) {
                    if (operation == QLatin1String("prompt-plan")
                        && requestId == m_aiPromptRequestId) {
                        m_aiPromptRequestId = 0;
                        qInfo() << "Cloud AI prompt plan failed, using local matching:" << error;
                        QVector<Track> tracks = moodify::buildPromptPlaylist(
                            m_pendingPrompt, m_pendingPromptInputs, 30);
                        if (tracks.isEmpty()) {
                            emit m_context.playerController.statusChanged(
                                tr("No songs matched that prompt"));
                            return;
                        }
                        m_context.playerController.playTrack(tracks.first(), tracks);
                        emit m_context.playerController.statusChanged(
                            tr("Prompt: %1").arg(m_pendingPrompt));
                    } else if (operation == QLatin1String("rerank")
                               && requestId == m_aiRerankRequestId) {
                        m_aiRerankRequestId = 0;
                        m_aiRerankInFlight = false;
                        qInfo() << "Cloud AI Discover rerank failed:" << error;
                        // Don't retry (and re-spend free-tier quota) on
                        // every rebuild for this snapshot.
                        QSettings().setValue(QStringLiteral("moodify/ai/lastRerankGeneratedAt"),
                                             m_pendingRerankGeneratedAt);
                    }
                });
    }
    refreshReleaseRadar();
    refreshPersonalizedSections();
    updateSectionVisibility();
}

void HomePage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refreshPersonalizedSections();
}

QWidget *HomePage::makeQuickPicks()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("Quick picks"), section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    m_quickPicksGrid = new QGridLayout;
    m_quickPicksGrid->setContentsMargins(0, 0, 0, 0);
    m_quickPicksGrid->setHorizontalSpacing(8);
    m_quickPicksGrid->setVerticalSpacing(8);
    layout->addLayout(m_quickPicksGrid);

    section->hide();
    m_quickPicksSection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::refreshQuickPicks()
{
    if (!m_quickPicksGrid || !m_quickPicksSection)
        return;

    while (QLayoutItem *item = m_quickPicksGrid->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            // Deferred: a clicked card may still be inside its own
            // mouseReleaseEvent stack when a rebuild runs.
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    m_quickPickCards.clear();

    // Pool = recently played + Top 50 chart tracks (de-duplicated), shown
    // in random order like Spotify's Quick picks. Refreshed whenever the
    // underlying data loads/updates.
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
    for (const Track &track : m_recentTracks)
        addToPool(track);
    for (const moodify::ChartTrack &chart : m_chartTracks) {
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

    for (int i = pool.size() - 1; i > 0; --i) {
        const int j = int(QRandomGenerator::global()->bounded(quint32(i + 1)));
        pool.swapItemsAt(i, j);
    }

    const int shown = qMin(8, pool.size());
    for (int i = 0; i < shown; ++i) {
        const Track &track = pool.at(i);
        m_context.artworkCache.requestArtwork(track);

        CardData card;
        card.title = track.title;
        card.subtitle = track.artist;
        card.coverKey = track.coverKey.isEmpty()
            ? moodify::ArtworkCache::keyFor(track)
            : track.coverKey;
        card.color1 = track.color1;
        card.color2 = track.color2;
        card.representative = track;
        card.kind = CardData::Song;

        auto *cardWidget = new QuickPickCard(m_context, m_quickPicksSection);
        cardWidget->setData(card);
        connect(cardWidget, &QuickPickCard::activated, this, [this, card] { playCard(m_context, card); });
        connect(cardWidget, &QuickPickCard::playRequested, this, [this, card] { playCard(m_context, card); });
        m_quickPickCards.append(cardWidget);
    }
    placeQuickPicks();

    setSectionHasContent(m_quickPicksSection, shown > 0);
}

void HomePage::placeQuickPicks()
{
    for (QWidget *card : std::as_const(m_quickPickCards))
        m_quickPicksGrid->removeWidget(card);
    for (int i = 0; i < m_quickPickCards.size(); ++i)
        m_quickPicksGrid->addWidget(m_quickPickCards.at(i), i / m_quickPickColumns,
                                    i % m_quickPickColumns);
    for (int column = 0; column < 4; ++column)
        m_quickPicksGrid->setColumnStretch(column, column < m_quickPickColumns ? 1 : 0);
}

void HomePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int spacing = m_quickPicksGrid ? m_quickPicksGrid->horizontalSpacing() : 0;
    const int fourWide = 4 * QuickPickCard::kMinWidth + 3 * spacing + kContentSideMargins
                         + style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int columns = width() >= fourWide ? 4 : 2;
    if (columns == m_quickPickColumns)
        return;
    m_quickPickColumns = columns;
    if (m_quickPicksGrid)
        placeQuickPicks();
}

QWidget *HomePage::makeLiveRecentRow()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *title = new QLabel(QStringLiteral("Recently played"), section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    m_liveRecentRow = new QHBoxLayout(container);
    m_liveRecentRow->setContentsMargins(0, 0, 0, 0);
    m_liveRecentRow->setSpacing(12);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    section->hide();
    m_liveRecentSection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::setRecentTracks(const QVector<Track> &tracks)
{
    m_recentTracks = tracks;
    if (!m_liveRecentRow || !m_liveRecentSection)
        return;

    while (QLayoutItem *item = m_liveRecentRow->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    const moodify::RadioPreferences tastePrefs = tastePreferences();
    int shown = 0;
    for (const Track &source : tracks) {
        if (shown >= 10)
            break;
        Track track = source;
        ensureDisplayData(track);
        if (!moodify::tasteEligible(track, tastePrefs))
            continue;

        CardData card;
        card.title = track.title;
        card.subtitle = track.artist;
        card.coverKey = track.coverKey;
        card.color1 = track.color1;
        card.color2 = track.color2;
        card.representative = track;
        card.kind = CardData::Song;

        auto *cardWidget = new MediaCardWidget(m_context, m_liveRecentSection);
        cardWidget->setData(card);
        connect(cardWidget, &MediaCardWidget::activated, this, [this, card] { openCard(m_context, card); });
        connect(cardWidget, &MediaCardWidget::playRequested, this, [this, card] { playCard(m_context, card); });
        m_liveRecentRow->addWidget(cardWidget);
        ++shown;
    }
    m_liveRecentRow->addStretch(1);
    setSectionHasContent(m_liveRecentSection, shown > 0);
    refreshQuickPicks();
}

QWidget *HomePage::makeCountryTopRow()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    m_countryTitle = new QLabel(QStringLiteral("Top songs in your country"), section);
    m_countryTitle->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(m_countryTitle);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    m_countryRow = new QHBoxLayout(container);
    m_countryRow->setContentsMargins(0, 0, 0, 0);
    m_countryRow->setSpacing(12);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    section->hide();
    m_countrySection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::setChartTracks(const QList<moodify::ChartTrack> &tracks,
                              const QString &country)
{
    m_chartTracks = tracks;
    if (!m_countryRow || !m_countrySection)
        return;

    while (QLayoutItem *item = m_countryRow->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    if (m_countryTitle) {
        const QString label = country.trimmed().isEmpty()
            ? QStringLiteral("your country")
            : country.trimmed().left(1).toUpper() + country.trimmed().mid(1);
        m_countryTitle->setText(QStringLiteral("Top 50 in %1").arg(label));
    }

    // Convertible playback context: clicking a card plays that track with
    // the whole chart as its queue (Next follows chart order).
    m_chartPlayList.clear();
    m_chartPlayList.reserve(tracks.size());
    for (const moodify::ChartTrack &chart : tracks) {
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
        ensureDisplayData(track);
        if (!moodify::tasteEligible(track, tastePreferences()))
            continue;
        m_chartPlayList.append(track);
    }
    m_context.trackRegistry.remember(m_chartPlayList);

    // Album-style cards (square cover, title, artist) in chart order.
    for (const Track &track : m_chartPlayList) {
        CardData card;
        card.title = track.title;
        card.subtitle = track.artist;
        card.coverKey = track.coverKey;
        card.color1 = track.color1;
        card.color2 = track.color2;
        card.representative = track;
        card.kind = CardData::Song;

        auto *cardWidget = new MediaCardWidget(m_context, m_countrySection);
        cardWidget->setData(card);
        connect(cardWidget, &MediaCardWidget::activated, this, [this, track] {
            m_context.playerController.playTrack(track, m_chartPlayList);
        });
        connect(cardWidget, &MediaCardWidget::playRequested, this, [this, track] {
            m_context.playerController.playTrack(track, m_chartPlayList);
        });
        m_countryRow->addWidget(cardWidget);
    }
    m_countryRow->addStretch(1);
    setSectionHasContent(m_countrySection, !m_chartPlayList.isEmpty());
    refreshQuickPicks();
}

QWidget *HomePage::makeReleaseRadarRow()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *title = new QLabel(QStringLiteral("Release Radar"), section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    m_radarRow = new QHBoxLayout(container);
    m_radarRow->setContentsMargins(0, 0, 0, 0);
    m_radarRow->setSpacing(12);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    section->hide();
    m_radarSection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::refreshReleaseRadar()
{
    if (!m_radarRow || !m_radarSection)
        return;

    QVector<moodify::ReleaseCandidate> candidates;
    for (const AlbumInfo &album : m_context.sampleData.albums()) {
        moodify::ReleaseCandidate candidate;
        candidate.title = album.title;
        candidate.artist = album.artist;
        candidate.year = album.year;
        if (!album.tracks.isEmpty())
            candidate.artworkUrl = album.tracks.first().artworkUrl;
        candidates.append(candidate);
    }
    for (const moodify::NotificationItem &item : m_context.backend.notifications()->notifications()) {
        if (item.category != moodify::NotificationCategory::NewRelease)
            continue;
        moodify::ReleaseCandidate candidate;
        candidate.title = item.subtitle.isEmpty() ? item.target : item.subtitle;
        candidate.artist = item.artist;
        candidate.artworkUrl = item.artworkUrl;
        candidates.append(candidate);
    }

    const QVector<moodify::ReleaseRadarItem> items = moodify::buildReleaseRadar(
        m_context.savedLibrary.artists(), m_context.savedLibrary.albums(), candidates);

    while (QLayoutItem *layoutItem = m_radarRow->takeAt(0)) {
        if (QWidget *widget = layoutItem->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete layoutItem;
    }

    for (const moodify::ReleaseRadarItem &item : items) {
        Track representative;
        representative.title = item.title;
        representative.artist = item.artist;
        representative.album = item.title;
        representative.artworkUrl = item.artworkUrl;
        representative.year = item.year;
        ensureDisplayData(representative);

        CardData card;
        card.title = item.title;
        card.subtitle = item.artist;
        card.coverKey = representative.coverKey;
        card.color1 = representative.color1;
        card.color2 = representative.color2;
        card.representative = representative;
        card.kind = CardData::Album;

        auto *cardWidget = new MediaCardWidget(m_context, m_radarSection);
        cardWidget->setData(card);
        connect(cardWidget, &MediaCardWidget::activated, this,
                [this, card] { openCard(m_context, card); });
        connect(cardWidget, &MediaCardWidget::playRequested, this,
                [this, card] { playCard(m_context, card); });
        m_radarRow->addWidget(cardWidget);
    }
    m_radarRow->addStretch(1);
    setSectionHasContent(m_radarSection, !items.isEmpty());
}

QWidget *HomePage::makePersonalizedRow(const QString &titleText, QWidget **sectionOut,
                                       QHBoxLayout **rowOut)
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *title = new QLabel(titleText, section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    auto *row = new QHBoxLayout(container);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(12);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    section->hide();
    *sectionOut = section;
    *rowOut = row;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

QWidget *HomePage::makePromptRow()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *title = new QLabel(tr("Prompt player"), section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto *row = new QHBoxLayout;
    m_promptEdit = new QLineEdit(section);
    m_promptEdit->setObjectName(QStringLiteral("PromptPlayerEdit"));
    m_promptEdit->setPlaceholderText(tr("Describe a vibe — e.g. something for a rainy drive"));
    m_promptEdit->setClearButtonEnabled(true);
    m_promptEdit->setFixedHeight(40);
    row->addWidget(m_promptEdit, 1);
    auto *playButton = new QPushButton(tr("Play"), section);
    playButton->setObjectName(QStringLiteral("GreenPill"));
    playButton->setAccessibleName(QStringLiteral("Play prompt"));
    playButton->setIcon(Theme::icon(QStringLiteral("sparkles"), Qt::black, 16));
    playButton->setCursor(Qt::PointingHandCursor);
    playButton->setFixedHeight(40);
    row->addWidget(playButton);
    layout->addLayout(row);

    connect(playButton, &QPushButton::clicked, this, [this] { playPrompt(); });
    connect(m_promptEdit, &QLineEdit::returnPressed, this, [this] { playPrompt(); });

    section->hide();
    m_promptSection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::focusPromptSection()
{
    // Using the button is the opt-in: re-enable the section even if it
    // was turned off in Settings, then reveal and focus the input.
    QSettings().setValue(QStringLiteral("moodify/settings/promptPlayer"), true);
    QSettings().sync();
    if (m_allButton)
        m_allButton->setChecked(true);
    applyFilter(QStringLiteral("All"));
    if (m_promptSection)
        setSectionHasContent(m_promptSection, true);
    if (m_scroll && m_content && m_promptSection) {
        const int y = m_promptSection->mapTo(m_content, QPoint(0, 0)).y();
        m_scroll->verticalScrollBar()->setValue(qMax(0, y - 16));
    }
    if (m_promptEdit) {
        m_promptEdit->setFocus();
        m_promptEdit->selectAll();
    }
}

void HomePage::playPrompt()
{
    const QString prompt = m_promptEdit ? m_promptEdit->text().trimmed() : QString();
    if (prompt.isEmpty())
        return;
    const moodify::PersonalizationInputs inputs = gatherPersonalizationInputs(m_context);

    // Cloud AI first when configured: the reply drives the same local
    // builder via a PromptPlan (see the promptPlanReady handler in the
    // constructor); failures fall back to the local keyword profiles.
    if (auto *ai = m_context.backend.ai(); ai && ai->isConfigured()) {
        m_pendingPrompt = prompt;
        m_pendingPromptInputs = inputs;
        const quint64 requestId = ai->requestPromptPlan(prompt);
        if (requestId != 0) {
            m_aiPromptRequestId = requestId;
            emit m_context.playerController.statusChanged(
                tr("Cloud AI is reading your prompt…"));
            return;
        }
    }

    const QVector<Track> tracks = moodify::buildPromptPlaylist(prompt, inputs, 30);
    if (tracks.isEmpty()) {
        emit m_context.playerController.statusChanged(
            tr("No songs matched that prompt"));
        return;
    }
    m_context.playerController.playTrack(tracks.first(), tracks);
    emit m_context.playerController.statusChanged(tr("Prompt: %1").arg(prompt));
}

void HomePage::refreshPersonalizedSections()
{
    if (!m_mixesRow || !m_mixesSection || !m_smartRow || !m_smartSection)
        return;
    if (m_promptSection) {
        setSectionHasContent(
            m_promptSection,
            QSettings().value(QStringLiteral("moodify/settings/promptPlayer"), true).toBool());
    }

    const qint64 now = QDateTime::currentDateTime().toSecsSinceEpoch();
    const QVector<moodify::SmartPlaylist> stored = m_context.localLibrary.smartPlaylists();
    const auto findStored = [&stored](const QString &name, const QString &kind)
        -> const moodify::SmartPlaylist * {
        for (const moodify::SmartPlaylist &playlist : stored) {
            if (playlist.name == name && playlist.kind == kind)
                return &playlist;
        }
        return nullptr;
    };

    // Fast path on later shows: nothing stale, keep the built cards.
    if (m_personalizedBuilt) {
        bool stale = false;
        for (const moodify::SmartPlaylist &playlist : stored) {
            if (moodify::personalMixIsStale(playlist.kind, playlist.generatedAt, now)) {
                stale = true;
                break;
            }
        }
        // The expected mixes may not exist yet in the store at all.
        stale = stale || stored.isEmpty();
        if (!stale)
            return;
    }

    const moodify::PersonalizationInputs inputs = gatherPersonalizationInputs(m_context);
    const int hour = QDateTime::fromSecsSinceEpoch(now).time().hour();
    const moodify::SmartPlaylist *storedDiscover =
        findStored(QStringLiteral("Discover Weekly"), QStringLiteral("discover-weekly"));
    const bool discoverStale = !storedDiscover
        || moodify::personalMixIsStale(storedDiscover->kind, storedDiscover->generatedAt, now);

    struct RenderItem {
        QString name;
        QVector<Track> tracks;
    };
    QVector<RenderItem> mixes;
    const auto resolveGenerated = [&](const moodify::GeneratedPlaylist &generated) {
        const moodify::SmartPlaylist *existing = findStored(generated.name, generated.kind);
        if (existing && !moodify::personalMixIsStale(generated.kind, existing->generatedAt, now))
            return existing->tracks;
        m_context.localLibrary.saveSmartPlaylist(generated.name, generated.kind, generated.params,
                                                 generated.tracks, now);
        return generated.tracks;
    };
    mixes.append({QStringLiteral("Discover Weekly"),
                  resolveGenerated(moodify::buildDiscoverWeekly(inputs))});
    mixes.append({QStringLiteral("Daily Mix"), resolveGenerated(moodify::buildDailyMix(inputs))});
    mixes.append({moodify::daylistName(hour),
                  resolveGenerated(moodify::buildDaylist(inputs, hour))});

    struct Preset {
        QString name;
        moodify::SmartRule rule;
    };
    const QVector<Preset> presets = {
        {QStringLiteral("On Repeat This Week"), {30, 0, 7, false}},
        {QStringLiteral("Rediscover Forgotten Favorites"), {30, 14, 0, false}},
        {QStringLiteral("Liked & Rarely Played"), {0, 30, 0, true}},
    };
    QVector<RenderItem> smart;
    for (const Preset &preset : presets) {
        moodify::GeneratedPlaylist generated;
        generated.name = preset.name;
        generated.kind = QStringLiteral("smart");
        generated.params = moodify::smartRuleToParams(preset.rule);
        generated.tracks = moodify::buildSmartPlaylist(preset.rule, inputs);
        smart.append({preset.name, resolveGenerated(generated)});
    }

    const auto renderRow = [this](QWidget *section, QHBoxLayout *row,
                                  const QVector<RenderItem> &items) {
        while (QLayoutItem *layoutItem = row->takeAt(0)) {
            if (QWidget *widget = layoutItem->widget()) {
                widget->hide();
                widget->deleteLater();
            }
            delete layoutItem;
        }
        int shown = 0;
        for (const RenderItem &item : items) {
            if (item.tracks.isEmpty())
                continue;
            Track representative = item.tracks.first();
            ensureDisplayData(representative);
            CardData card;
            card.title = item.name;
            card.subtitle = tr("%n track(s)", nullptr, item.tracks.size());
            card.coverKey = representative.coverKey;
            card.color1 = representative.color1;
            card.color2 = representative.color2;
            card.representative = representative;
            card.kind = CardData::Playlist;
            auto *cardWidget = new MediaCardWidget(m_context, section);
            cardWidget->setData(card);
            const QVector<Track> tracks = item.tracks;
            const QString name = item.name;
            connect(cardWidget, &MediaCardWidget::activated, this,
                    [this, name, tracks] {
                        emit m_context.navigation.openTracksRequested(name, tracks);
                    });
            connect(cardWidget, &MediaCardWidget::playRequested, this,
                    [this, tracks] {
                        if (!tracks.isEmpty())
                            m_context.playerController.playTrack(tracks.first(), tracks);
                    });
            row->addWidget(cardWidget);
            ++shown;
        }
        row->addStretch(1);
        setSectionHasContent(section, shown > 0);
    };

    renderRow(m_mixesSection, m_mixesRow, mixes);
    renderRow(m_smartSection, m_smartRow, smart);
    m_personalizedBuilt = true;

    // Cloud AI rerank of the weekly Discover snapshot (one free-tier
    // call per weekly refresh; `moodify/ai/lastRerankGeneratedAt`
    // prevents re-requesting the same snapshot on every rebuild/launch).
    if (auto *ai = m_context.backend.ai();
        ai && ai->isConfigured() && !m_aiRerankInFlight) {
        for (const moodify::SmartPlaylist &playlist :
             m_context.localLibrary.smartPlaylists()) {
            if (playlist.kind != QLatin1String("discover-weekly")
                || playlist.tracks.size() < 2
                || playlist.generatedAt
                    == QSettings().value(QStringLiteral("moodify/ai/lastRerankGeneratedAt"), 0)
                           .toLongLong()) {
                continue;
            }
            m_pendingRerankTracks = playlist.tracks;
            if (m_pendingRerankTracks.size() > 30)
                m_pendingRerankTracks.resize(30);
            m_pendingRerankGeneratedAt = playlist.generatedAt;
            const quint64 requestId =
                ai->requestRerank(QStringLiteral("Discover Weekly"), m_pendingRerankTracks);
            if (requestId != 0) {
                m_aiRerankRequestId = requestId;
                m_aiRerankInFlight = true;
            }
            break;
        }
    }

    // Augment a stale Discover Weekly with real catalogs (keyless
    // Deezer radio + iTunes search seeded by top artists/genres). The
    // local build above renders immediately; results merge in async.
    if (discoverStale && !m_discoverFetchInFlight) {
        QStringList seedArtists;
        for (const moodify::TopArtist &artist : inputs.topArtists30d) {
            if (!seedArtists.contains(artist.name, Qt::CaseInsensitive))
                seedArtists.append(artist.name);
        }
        if (seedArtists.isEmpty()) {
            for (const Track &track : inputs.history) {
                if (!track.artist.isEmpty()
                    && !seedArtists.contains(track.artist, Qt::CaseInsensitive))
                    seedArtists.append(track.artist);
                if (seedArtists.size() >= 3)
                    break;
            }
        }
        QStringList seedGenres;
        for (const moodify::TopTrack &entry : inputs.topTracks30d) {
            const QString genre = entry.track.genre.trimmed();
            if (!genre.isEmpty() && !seedGenres.contains(genre, Qt::CaseInsensitive))
                seedGenres.append(genre);
            if (seedGenres.size() >= 2)
                break;
        }
        m_discoverFetchInFlight = true;
        m_context.backend.recommendations()->fetchRecommendations(seedArtists, seedGenres,
                                                                  int(now));
    }
}

moodify::RadioPreferences HomePage::tastePreferences() const
{
    moodify::RadioPreferences prefs;
    prefs.hiddenTrackKeys = QSet<QString>(
        m_context.localLibrary.tasteFeedbackKeys(moodify::TasteFeedbackKind::Hide).begin(),
        m_context.localLibrary.tasteFeedbackKeys(moodify::TasteFeedbackKind::Hide).end());
    prefs.bannedArtistKeys = QSet<QString>(
        m_context.localLibrary.tasteFeedbackKeys(moodify::TasteFeedbackKind::BanArtist).begin(),
        m_context.localLibrary.tasteFeedbackKeys(moodify::TasteFeedbackKind::BanArtist).end());
    return prefs;
}

QWidget *HomePage::makeCardRow(const QString &titleText, const QVector<CardData> &cards,
                               const QString &category)
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *title = new QLabel(titleText, section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    auto *row = new QHBoxLayout(container);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(12);

    for (const CardData &data : cards) {
        auto *card = new MediaCardWidget(m_context, container);
        card->setData(data);
        connect(card, &MediaCardWidget::activated, this, [this, data] { openCard(m_context, data); });
        connect(card, &MediaCardWidget::playRequested, this, [this, data] { playCard(m_context, data); });
        row->addWidget(card);
    }
    row->addStretch(1);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    m_sections.append({section, category, true});
    return section;
}

void HomePage::applyFilter(const QString &filter)
{
    m_filter = filter;
    updateSectionVisibility();
}

void HomePage::setSectionHasContent(QWidget *widget, bool hasContent)
{
    for (Section &section : m_sections) {
        if (section.widget == widget)
            section.hasContent = hasContent;
    }
    updateSectionVisibility();
}

void HomePage::updateSectionVisibility()
{
    bool anyVisible = false;
    for (const Section &section : std::as_const(m_sections)) {
        bool matchesFilter = true;
        if (m_filter == QLatin1String("Music"))
            matchesFilter = section.category != QLatin1String("podcast");
        else if (m_filter == QLatin1String("Podcasts"))
            matchesFilter = section.category == QLatin1String("podcast");
        const bool visible = matchesFilter && section.hasContent;
        section.widget->setVisible(visible);
        anyVisible = anyVisible || visible;
    }
    if (m_emptyLabel) {
        m_emptyLabel->setText(m_filter == QLatin1String("Podcasts")
                                  ? QStringLiteral("No podcasts yet")
                                  : QStringLiteral("Nothing here yet"));
        m_emptyLabel->setVisible(!anyVisible);
    }
}
