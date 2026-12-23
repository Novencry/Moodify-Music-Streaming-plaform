#include "SearchPage.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Backend.h"
#include "BarsLoader.h"
#include "BrowseTile.h"
#include "DeezerAlbumClient.h"
#include "JamendoClient.h"
#include "RadioBrowserClient.h"
#include "CardActions.h"
#include "LocalLibrary.h"
#include "CardFactory.h"
#include "MediaCardWidget.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SearchArtists.h"
#include "SpotifyClient.h"
#include "Theme.h"
#include "WrapLayout.h"
#include "TrackRegistry.h"
#include "TrackRowWidget.h"
#include "YtDlp.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMetaObject>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShowEvent>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>


using namespace moodify;
namespace {

void clearLayoutRecursive(QLayout *layout)
{
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            delete widget;
        } else if (QLayout *child = item->layout()) {
            clearLayoutRecursive(child);
            delete child;
        }
        delete item;
    }
}

QPushButton *makeChip(QWidget *parent, const QString &text)
{
    auto *chip = new QPushButton(text, parent);
    chip->setProperty("chip", true);
    chip->setCheckable(true);
    chip->setCursor(Qt::PointingHandCursor);
    chip->setFixedHeight(Theme::scaled(32));
    return chip;
}

}

SearchPage::SearchPage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_defaultView = new QWidget(this);
    m_resultsView = new QWidget(this);
    root->addWidget(m_defaultView);
    root->addWidget(m_resultsView);
    m_resultsView->hide();

    m_searchHistory =
        QSettings().value(QStringLiteral("moodify/searchHistory"), QStringList{}).toStringList();

    buildDefaultView();
    buildResultsView();

    // Records a search into history once the query has settled (1.5s
    // without edits), so every executed search is captured even when it
    // was triggered programmatically (completer, chips, tiles) rather
    // than by pressing Enter. Typing pauses shorter than this just
    // restart the timer, avoiding partial-query junk.
    m_historyTimer = new QTimer(this);
    m_historyTimer->setSingleShot(true);
    m_historyTimer->setInterval(1500);
    connect(m_historyTimer, &QTimer::timeout, this, [this] { recordSearch(m_query); });

    // Provider completions arrive in bursts; coalesce them into one
    // preparation 120 ms after the last arrival. The preparation
    // itself (merge/dedup/card data) runs on the thread pool; only
    // widget construction stays on the GUI thread (applyResults).
    m_rebuildTimer = new QTimer(this);
    m_rebuildTimer->setSingleShot(true);
    m_rebuildTimer->setInterval(120);
    connect(m_rebuildTimer, &QTimer::timeout, this, [this] {
        if (!m_query.isEmpty())
            prepareResultsAsync();
    });

    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(420);
    connect(m_debounce, &QTimer::timeout, this, [this] {
        if (m_query.isEmpty())
            return;
        bool servedFromCache = false;
        const auto providerKey = [](const char *provider, int limit, const QString &query) {
            return QStringLiteral("%1:%2:%3").arg(QString::fromLatin1(provider)).arg(limit).arg(query);
        };
        m_remoteQuery = m_query;
        if (const QVector<Track> *cached =
                cachedProviderResult(providerKey("yt", m_remoteLimit, m_query))) {
            m_remoteTracks = *cached;
            m_searching = false;
            m_remoteError.clear();
            servedFromCache = true;
        } else {
            m_searching = true;
            m_context.backend.ytdlp()->search(m_query, m_remoteLimit);
        }
        if (m_context.backend.spotify()->isAuthenticated()) {
            m_spotifyQuery = m_query;
            if (const QVector<Track> *cached =
                    cachedProviderResult(providerKey("spotify", m_spotifyLimit, m_query))) {
                m_spotifyTracks = *cached;
                servedFromCache = true;
            } else {
                m_context.backend.spotify()->searchTracks(m_query, m_spotifyLimit);
            }
            m_podcastQuery = m_query;
            if (const QVector<Track> *cached =
                    cachedProviderResult(providerKey("podcast", 10, m_query))) {
                m_podcastTracks = *cached;
                servedFromCache = true;
            } else {
                m_context.backend.spotify()->searchPodcasts(m_query, 10);
            }
        }
        if (m_context.backend.jamendo()->isConfigured()) {
            m_jamendoQuery = m_query;
            if (const QVector<Track> *cached =
                    cachedProviderResult(providerKey("jamendo", m_jamendoLimit, m_query))) {
                m_jamendoTracks = *cached;
                servedFromCache = true;
            } else {
                m_context.backend.jamendo()->searchTracks(m_query, m_jamendoLimit);
            }
        }
        // Live radio (radio-browser.info) is keyless too: station
        // name search, shown as its own section.
        m_radioQuery = m_query;
        if (const QVector<Track> *cached =
                cachedProviderResult(providerKey("radiobrowser", 15, m_query))) {
            m_radioTracks = *cached;
            servedFromCache = true;
        } else {
            m_context.backend.radioBrowser()->searchStations(m_query, 15);
        }
        // Deezer needs no key/account, so it always runs; it is the
        // fallback catalog when Spotify is not connected.
        m_deezerQuery = m_query;
        if (const QVector<Track> *cached =
                cachedProviderResult(providerKey("deezer", m_deezerLimit, m_query))) {
            m_deezerTracks = *cached;
            servedFromCache = true;
        } else {
            m_context.backend.deezerAlbumClient()->searchTracks(m_query, m_deezerLimit);
        }
        if (servedFromCache)
            scheduleRebuild();
        if (m_activeFilterId >= 5)
            fetchVariantResults(m_activeFilterId);
    });

    YtDlp *ytdlp = m_context.backend.ytdlp();
    connect(ytdlp, &YtDlp::searchFinished, this, [this](const QVector<Track> &tracks) {
        // The isEmpty() check matters: with the query cleared, both
        // stored query and current query are "" and would compare
        // equal, resurrecting stale results (cancelSearch on clear
        // makes this belt-and-braces).
        if (m_query.isEmpty() || m_remoteQuery != m_query)
            return;
        qInfo() << "YouTube search results:" << tracks.size() << "for" << m_query;
        m_searching = false;
        m_remoteTracks = tracks;
        for (Track &track : m_remoteTracks)
            ensureDisplayData(track);
        m_remoteError.clear();
        storeProviderResult(
            QStringLiteral("yt:%1:%2").arg(m_remoteLimit).arg(m_remoteQuery), m_remoteTracks);
        if (!m_query.isEmpty())
            scheduleRebuild();
    });
    connect(ytdlp, &YtDlp::searchFailed, this, [this](const QString &error) {
        if (m_query.isEmpty() || m_remoteQuery != m_query)
            return;
        qWarning() << "YouTube search failed:" << error;
        m_searching = false;
        m_remoteTracks.clear();
        m_remoteError = error;
        if (!m_query.isEmpty())
            scheduleRebuild();
    });

    SpotifyClient *spotify = m_context.backend.spotify();
    connect(spotify, &SpotifyClient::searchFinished, this, [this](const QVector<Track> &tracks) {
        if (m_query.isEmpty() || m_spotifyQuery != m_query)
            return;
        qInfo() << "Spotify search results:" << tracks.size() << "for" << m_query;
        m_spotifyTracks = tracks;
        for (Track &track : m_spotifyTracks)
            ensureDisplayData(track);
        storeProviderResult(
            QStringLiteral("spotify:%1:%2").arg(m_spotifyLimit).arg(m_spotifyQuery), m_spotifyTracks);
        if (!m_query.isEmpty())
            scheduleRebuild();
    });
    connect(spotify, &SpotifyClient::searchFailed, this, [this](const QString &) {
        if (m_query.isEmpty() || m_spotifyQuery != m_query)
            return;
        m_spotifyTracks.clear();
        if (!m_query.isEmpty())
            scheduleRebuild();
    });

    JamendoClient *jamendo = m_context.backend.jamendo();
    connect(jamendo, &JamendoClient::tracksLoaded, this,
            [this](const QString &query, const QVector<Track> &tracks) {
                if (m_query.isEmpty() || m_jamendoQuery != m_query || query != m_query)
                    return;
                qInfo() << "Jamendo search results:" << tracks.size() << "for" << m_query;
                m_jamendoTracks = tracks;
                for (Track &track : m_jamendoTracks)
                    ensureDisplayData(track);
                storeProviderResult(
                    QStringLiteral("jamendo:%1:%2").arg(m_jamendoLimit).arg(query), m_jamendoTracks);
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });
    connect(jamendo, &JamendoClient::searchFailed, this,
            [this](const QString &query, const QString &error) {
                if (m_query.isEmpty() || m_jamendoQuery != m_query || query != m_query)
                    return;
                qWarning() << "Jamendo search failed:" << error;
                m_jamendoTracks.clear();
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });

    RadioBrowserClient *radioBrowser = m_context.backend.radioBrowser();
    connect(radioBrowser, &RadioBrowserClient::tracksLoaded, this,
            [this](const QString &query, const QVector<Track> &tracks) {
                if (m_query.isEmpty() || m_radioQuery != m_query || query != m_query)
                    return;
                qInfo() << "Radio Browser search results:" << tracks.size() << "for" << m_query;
                m_radioTracks = tracks;
                for (Track &track : m_radioTracks)
                    ensureDisplayData(track);
                storeProviderResult(
                    QStringLiteral("radiobrowser:15:%1").arg(query), m_radioTracks);
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });
    connect(radioBrowser, &RadioBrowserClient::searchFailed, this,
            [this](const QString &query, const QString &error) {
                if (m_query.isEmpty() || m_radioQuery != m_query || query != m_query)
                    return;
                qWarning() << "Radio Browser search failed:" << error;
                m_radioTracks.clear();
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });

    DeezerAlbumClient *deezer = m_context.backend.deezerAlbumClient();
    connect(deezer, &DeezerAlbumClient::trackSearchLoaded, this,
            [this](const QVector<Track> &tracks) {
                if (m_query.isEmpty() || m_deezerQuery != m_query)
                    return;
                qInfo() << "Deezer search results:" << tracks.size() << "for" << m_query;
                m_deezerTracks = tracks;
                for (Track &track : m_deezerTracks)
                    ensureDisplayData(track);
                storeProviderResult(
                    QStringLiteral("deezer:%1:%2").arg(m_deezerLimit).arg(m_deezerQuery), m_deezerTracks);
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });
    connect(deezer, &DeezerAlbumClient::trackSearchFailed, this,
            [this](const QString &error) {
                if (m_query.isEmpty() || m_deezerQuery != m_query)
                    return;
                qWarning() << "Deezer search failed:" << error;
                m_deezerTracks.clear();
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });

    connect(spotify, &SpotifyClient::podcastSearchFinished, this,
            [this](const QVector<Track> &tracks) {
                if (m_query.isEmpty() || m_podcastQuery != m_query)
                    return;
                m_podcastTracks.clear();
                for (const Track &track : tracks) {
                    Track copy = track;
                    ensureDisplayData(copy);
                    m_podcastTracks.append(copy);
                }
                storeProviderResult(
                    QStringLiteral("podcast:10:%1").arg(m_podcastQuery), m_podcastTracks);
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });
    connect(spotify, &SpotifyClient::podcastSearchFailed, this,
            [](const QString &error) { qWarning() << "Spotify podcast search failed:" << error; });

    m_variantSearcher = new YtDlp(this);
    connect(m_variantSearcher, &YtDlp::searchFinished, this,
            [this](const QVector<Track> &tracks) {
                if (m_query.isEmpty() || m_variantQuery != m_query)
                    return;
                QVector<Track> &destination =
                    m_pendingVariantKind == 8 ? m_podcastTracks : m_variantTracks;
                for (const Track &source : tracks) {
                    Track track = source;
                    ensureDisplayData(track);
                    bool duplicate = false;
                    for (const Track &existing : std::as_const(destination)) {
                        if (existing == track) {
                            duplicate = true;
                            break;
                        }
                    }
                    if (!duplicate)
                        destination.append(track);
                }
                if (!m_query.isEmpty())
                    scheduleRebuild();
            });
    connect(m_variantSearcher, &YtDlp::searchFailed, this,
            [](const QString &error) { qWarning() << "Variant search failed:" << error; });
}

void SearchPage::buildDefaultView()
{
    auto *layout = new QVBoxLayout(m_defaultView);
    layout->setContentsMargins(0, 0, 0, 0);

    auto *scroll = new QScrollArea(m_defaultView);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(24, 8, 24, 24);
    contentLayout->setSpacing(22);

    m_recentRow = new QWidget(content);
    auto *recentLayout = new QVBoxLayout(m_recentRow);
    recentLayout->setContentsMargins(0, 0, 0, 0);
    recentLayout->setSpacing(10);

    auto *recentHeader = new QHBoxLayout;
    auto *recentTitle = new QLabel(QStringLiteral("Recent searches"), m_recentRow);
    recentTitle->setFont(Theme::font(18, QFont::Bold));
    auto *dismiss = new QToolButton(m_recentRow);
    dismiss->setObjectName(QStringLiteral("IconButton"));
    dismiss->setIcon(Theme::icon(QStringLiteral("close"), Theme::muted(), 14));
    dismiss->setToolTip(tr("Clear recent searches"));
    dismiss->setCursor(Qt::PointingHandCursor);
    recentHeader->addWidget(recentTitle);
    recentHeader->addStretch(1);
    recentHeader->addWidget(dismiss);
    recentLayout->addLayout(recentHeader);

    m_recentChipsLayout = new QGridLayout;
    m_recentChipsLayout->setContentsMargins(0, 0, 0, 0);
    m_recentChipsLayout->setHorizontalSpacing(8);
    m_recentChipsLayout->setVerticalSpacing(8);
    recentLayout->addLayout(m_recentChipsLayout);
    contentLayout->addWidget(m_recentRow);

    refreshRecentSearches();
    connect(dismiss, &QToolButton::clicked, this, [this] { clearSearchHistory(); });

    auto *browseTitle = new QLabel(QStringLiteral("Browse all"), content);
    browseTitle->setObjectName(QStringLiteral("SectionTitle"));
    contentLayout->addWidget(browseTitle);

    auto *tileContainer = new QWidget(content);
    m_tileGrid = new QGridLayout(tileContainer);
    m_tileGrid->setContentsMargins(0, 0, 0, 0);
    m_tileGrid->setHorizontalSpacing(12);
    m_tileGrid->setVerticalSpacing(12);

    struct Category {
        const char *title;
        const char *color;
        const char *cover;
    };
    // Cover keys are seeded from the category title itself (generated
    // gradient art), not from placeholder sample album names.
    const Category categories[] = {
        {"Podcasts", "#E13300", "Podcasts"},
        {"Live Events", "#7358FF", "Live Events"},
        {"Made For You", "#1E3264", "Made For You"},
        {"New Releases", "#E8115B", "New Releases"},
        {"Pop", "#8400E7", "Pop"},
        {"Hip-Hop", "#BA5D07", "Hip-Hop"},
        {"Rock", "#A0332D", "Rock"},
        {"Chill", "#27856A", "Chill"},
    };
    for (const Category &category : categories) {
        auto *tile = new BrowseTile(m_context, tileContainer);
        tile->setCategory(QString::fromLatin1(category.title), QColor(category.color),
                          QString::fromLatin1(category.cover));
        tile->setMinimumHeight(108);
        connect(tile, &BrowseTile::clicked, this, [this](const QString &name) {
            emit searchRequested(name);
        });
        m_tiles.append(tile);
    }
    contentLayout->addWidget(tileContainer);
    contentLayout->addStretch(1);

    scroll->setWidget(content);
    layout->addWidget(scroll);
    relayoutTiles();
}

void SearchPage::buildResultsView()
{
    auto *layout = new QVBoxLayout(m_resultsView);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *chipBar = new QWidget(m_resultsView);
    auto *chipLayout = new WrapLayout(chipBar);
    chipLayout->setContentsMargins(24, 8, 24, 8);
    chipLayout->setSpacing(8);
    m_filterAll = makeChip(chipBar, QStringLiteral("All"));
    m_filterSongs = makeChip(chipBar, QStringLiteral("Songs"));
    m_filterArtists = makeChip(chipBar, QStringLiteral("Artists"));
    m_filterPlaylists = makeChip(chipBar, QStringLiteral("Playlists"));
    m_filterAlbums = makeChip(chipBar, QStringLiteral("Albums"));
    m_filterMusicVideos = makeChip(chipBar, QStringLiteral("Music Videos"));
    m_filterCovers = makeChip(chipBar, QStringLiteral("Covers"));
    m_filterRemixes = makeChip(chipBar, QStringLiteral("Remixes"));
    m_filterPodcasts = makeChip(chipBar, QStringLiteral("Podcasts"));
    m_filterAll->setChecked(true);
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(m_filterAll, 0);
    group->addButton(m_filterSongs, 1);
    group->addButton(m_filterArtists, 2);
    group->addButton(m_filterPlaylists, 3);
    group->addButton(m_filterAlbums, 4);
    group->addButton(m_filterMusicVideos, 5);
    group->addButton(m_filterCovers, 6);
    group->addButton(m_filterRemixes, 7);
    group->addButton(m_filterPodcasts, 8);
    for (QPushButton *chip : {m_filterAll, m_filterSongs, m_filterArtists, m_filterPlaylists,
                              m_filterAlbums, m_filterMusicVideos, m_filterCovers,
                              m_filterRemixes, m_filterPodcasts})
        chipLayout->addWidget(chip);
    m_originalOnlyCheck = new QCheckBox(QStringLiteral("Originals only"), chipBar);
    m_originalOnlyCheck->setCursor(Qt::PointingHandCursor);
    m_originalOnlyCheck->setFixedHeight(Theme::scaled(32)); // in line with the chips
    m_originalOnlyCheck->setChecked(
        QSettings().value(QStringLiteral("moodify/settings/originalsOnly"), false).toBool());
    m_originalOnlyCheck->setToolTip(QStringLiteral(
        "Show only original recordings (hides music videos, covers, remixes and live versions)"));
    chipLayout->addWidget(m_originalOnlyCheck);
    connect(m_originalOnlyCheck, &QCheckBox::toggled, this, [this](bool checked) {
        QSettings().setValue(QStringLiteral("moodify/settings/originalsOnly"), checked);
        prepareResultsAsync();
    });
    layout->addWidget(chipBar);
    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        m_activeFilterId = id;
        if (id >= 5)
            fetchVariantResults(id);
        prepareResultsAsync();
    });

    auto *scroll = new QScrollArea(m_resultsView);
    m_resultsScroll = scroll;
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(scroll->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this](int value) {
                QScrollBar *bar = m_resultsScroll->verticalScrollBar();
                if (bar && value >= bar->maximum() - 240)
                    fetchMoreResults();
            });
    m_resultsContent = new QWidget(scroll);
    m_resultsLayout = new QVBoxLayout(m_resultsContent);
    m_resultsLayout->setContentsMargins(24, 8, 24, 24);
    m_resultsLayout->setSpacing(24);
    scroll->setWidget(m_resultsContent);
    layout->addWidget(scroll, 1);
}

void SearchPage::setQuery(const QString &query)
{
    const QString trimmed = query.trimmed();
    const bool changed = trimmed != m_query;
    // Typing with an empty result set (the common case while a search
    // is in flight): the results view only holds the status label, so
    // retargeting its text is enough; the old code deleted and rebuilt
    // the whole results tree on every keystroke.
    const bool showingEmptyState = changed && m_statusLabel && m_resultsView->isVisible()
        && m_remoteTracks.isEmpty() && m_spotifyTracks.isEmpty()
        && m_jamendoTracks.isEmpty() && m_radioTracks.isEmpty() && m_deezerTracks.isEmpty() && m_variantTracks.isEmpty()
        && m_podcastTracks.isEmpty();
    if (changed) {
        // Invalidate any preparation/deferred section batch built
        // for the previous query, and abandon the variant search:
        // its results are discarded by the query guard anyway, so
        // letting yt-dlp keep running only burns a core.
        ++m_queryGeneration;
        ++m_prepGeneration;
        ++m_applyGeneration;
        m_searching = false;
        m_fetchingMore = false;
        m_pendingVariantKind = -1;
        if (m_variantSearcher)
            m_variantSearcher->cancelSearch();
        m_remoteTracks.clear();
        m_spotifyTracks.clear();
        m_jamendoTracks.clear();
        m_jamendoQuery.clear();
        m_radioTracks.clear();
        m_radioQuery.clear();
        m_deezerTracks.clear();
        m_deezerQuery.clear();
        m_variantTracks.clear();
        m_podcastTracks.clear();
        m_variantQuery.clear();
        m_podcastQuery.clear();
        m_remoteLimit = 12;
        m_spotifyLimit = 10;
        m_jamendoLimit = 15;
        m_deezerLimit = 20;
        m_remoteError.clear();
        m_remoteQuery.clear();
        m_spotifyQuery.clear();
    }
    m_query = trimmed;
    const bool hasQuery = !m_query.isEmpty();
    m_defaultView->setVisible(!hasQuery);
    m_resultsView->setVisible(hasQuery);
    if (hasQuery) {
        m_searching = true;
        if (showingEmptyState && m_statusLabel) {
            m_statusLabel->setText(tr("Searching for \"%1\"…").arg(m_query));
            // Bars loader next to the retargeted status label (the
            // typing path deliberately avoids a full rebuild).
            if (!m_searchLoader && m_resultsLayout) {
                m_searchLoader = new BarsLoaderWidget(m_resultsContent);
                const int labelIndex = m_resultsLayout->indexOf(m_statusLabel);
                m_resultsLayout->insertWidget(qMax(0, labelIndex), m_searchLoader, 0,
                                              Qt::AlignCenter);
            }
        } else {
            prepareResultsAsync();
        }
        if (m_debounce)
            m_debounce->start();
        if (m_historyTimer)
            m_historyTimer->start();
    } else {
        // Query cleared: stop every pending timer and abandon every
        // in-flight provider search. Previously the searches kept
        // running (yt-dlp processes included) and their finishes
        // could resurrect the just-cleared results; the handlers'
        // stored-query guards compare "" == "" in this state.
        if (m_historyTimer)
            m_historyTimer->stop();
        if (m_debounce)
            m_debounce->stop();
        if (m_rebuildTimer)
            m_rebuildTimer->stop();
        m_prepDirty = false;
        m_searching = false;
        m_fetchingMore = false;
        m_context.backend.ytdlp()->cancelSearch();
        if (m_variantSearcher)
            m_variantSearcher->cancelSearch();
        m_context.backend.spotify()->cancelSearch();
        m_context.backend.deezerAlbumClient()->cancelSearch();
        m_context.backend.jamendo()->cancelSearch();
        if (m_searchLoader) {
            m_resultsLayout->removeWidget(m_searchLoader);
            delete m_searchLoader;
            m_searchLoader = nullptr;
        }
        relayoutTiles();
    }
}

void SearchPage::recordSearch(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;

    QStringList updated;
    updated.reserve(m_searchHistory.size() + 1);
    updated.append(trimmed);
    for (const QString &existing : m_searchHistory) {
        if (existing.compare(trimmed, Qt::CaseInsensitive) != 0)
            updated.append(existing);
    }
    while (updated.size() > 20)
        updated.removeLast();

    if (updated == m_searchHistory)
        return;
    m_searchHistory = updated;
    saveSearchHistory();
    refreshRecentSearches();
    emit historyChanged(m_searchHistory);
}

void SearchPage::clearSearchHistory()
{
    if (m_searchHistory.isEmpty())
        return;
    m_searchHistory.clear();
    saveSearchHistory();
    refreshRecentSearches();
    emit historyChanged(m_searchHistory);
}

void SearchPage::saveSearchHistory() const
{
    QSettings settings;
    settings.setValue(QStringLiteral("moodify/searchHistory"), m_searchHistory);
    settings.sync();
}

void SearchPage::refreshRecentSearches()
{
    if (!m_recentChipsLayout || !m_recentRow)
        return;

    while (QLayoutItem *item = m_recentChipsLayout->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
        delete item;
    }

    constexpr int columns = 4;
    for (int i = 0; i < m_searchHistory.size(); ++i) {
        const QString term = m_searchHistory.at(i);
        auto *chip = makeChip(m_recentRow, term);
        chip->setIcon(Theme::icon(QStringLiteral("search"), Theme::muted(), 14));
        chip->setLayoutDirection(Qt::LeftToRight);
        connect(chip, &QPushButton::clicked, this, [this, term] {
            recordSearch(term);
            emit searchRequested(term);
        });
        m_recentChipsLayout->addWidget(chip, i / columns, i % columns);
    }
    for (int column = 0; column < columns; ++column)
        m_recentChipsLayout->setColumnStretch(column, 1);

    m_recentRow->setVisible(!m_searchHistory.isEmpty());
}

void SearchPage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_tileGrid)
        relayoutTiles();
}

void SearchPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_tileGrid)
        relayoutTiles();
}

void SearchPage::relayoutTiles()
{
    if (!m_tileGrid || m_tiles.isEmpty())
        return;

    const int columns = qBound(2, (width() - 48) / 200, 6);
    // resizeEvent fires per drag tick: only rebuild the grid when the
    // column count actually changes (same guard as the sidebar chips).
    if (columns == m_tileColumns)
        return;
    m_tileColumns = columns;

    while (QLayoutItem *item = m_tileGrid->takeAt(0))
        delete item;

    for (int i = 0; i < m_tiles.size(); ++i)
        m_tileGrid->addWidget(m_tiles.at(i), i / columns, i % columns);
    for (int column = 0; column < 6; ++column)
        m_tileGrid->setColumnStretch(column, column < columns ? 1 : 0);
}

void SearchPage::clearLayout(QVBoxLayout *layout)
{
    clearLayoutRecursive(layout);
}

const QVector<Track> *SearchPage::cachedProviderResult(const QString &key) const
{
    const auto it = m_providerCache.constFind(key);
    return it == m_providerCache.constEnd() ? nullptr : &it.value();
}

void SearchPage::storeProviderResult(const QString &key, const QVector<Track> &tracks)
{
    constexpr int kMaxProviderCacheEntries = 96;
    if (!m_providerCache.contains(key))
        m_providerCacheOrder.append(key);
    m_providerCache[key] = tracks;
    while (m_providerCacheOrder.size() > kMaxProviderCacheEntries)
        m_providerCache.remove(m_providerCacheOrder.takeFirst());
}

void SearchPage::fetchMoreResults()
{
    if (m_query.isEmpty() || m_fetchingMore)
        return;
    const bool canGrow = m_remoteLimit < 60 || m_spotifyLimit < 50 || m_jamendoLimit < 50
                         || m_deezerLimit < 50;
    if (!canGrow)
        return;
    m_fetchingMore = true;
    QTimer::singleShot(1500, this, [this] { m_fetchingMore = false; });

    m_remoteLimit = qMin(60, m_remoteLimit + 18);
    m_spotifyLimit = qMin(50, m_spotifyLimit + 20);
    m_jamendoLimit = qMin(50, m_jamendoLimit + 15);
    m_deezerLimit = qMin(50, m_deezerLimit + 15);

    m_remoteQuery = m_query;
    m_context.backend.ytdlp()->search(m_query, m_remoteLimit);
    if (m_context.backend.spotify()->isAuthenticated()) {
        m_spotifyQuery = m_query;
        m_context.backend.spotify()->searchTracks(m_query, m_spotifyLimit);
    }
    if (m_context.backend.jamendo()->isConfigured()) {
        m_jamendoQuery = m_query;
        m_context.backend.jamendo()->searchTracks(m_query, m_jamendoLimit);
    }
    m_deezerQuery = m_query;
    m_context.backend.deezerAlbumClient()->searchTracks(m_query, m_deezerLimit);
    if (m_activeFilterId >= 5)
        fetchVariantResults(m_activeFilterId);
}

void SearchPage::fetchVariantResults(int filterId)
{
    if (!m_variantSearcher || m_query.isEmpty())
        return;
    QString suffix;
    if (filterId == 5)
        suffix = QStringLiteral("official music video");
    else if (filterId == 6)
        suffix = QStringLiteral("cover");
    else if (filterId == 7)
        suffix = QStringLiteral("remix");
    else if (filterId == 8)
        suffix = QStringLiteral("podcast");
    else
        return;

    m_pendingVariantKind = filterId;
    m_variantQuery = m_query;
    m_variantSearcher->search(m_query + QLatin1Char(' ') + suffix, 15);
}

void SearchPage::playSectionTrack(const Track &track, const QVector<Track> &context)
{
    if (track.id.startsWith(QStringLiteral("radiobrowser:")))
        m_context.backend.radioBrowser()->registerClick(
            track.id.mid(QStringLiteral("radiobrowser:").size()));
    m_context.playerController.playTrack(track, context);
}

void SearchPage::scheduleRebuild()
{
    if (m_rebuildTimer)
        m_rebuildTimer->start();
    else
        prepareResultsAsync();
}

void SearchPage::prepareResultsAsync()
{
    if (m_query.isEmpty() || !m_resultsLayout)
        return;
    if (m_prepInFlight) {
        // A preparation is already running on the pool: remember to
        // rerun it with the newest provider snapshot once it lands
        // instead of queueing one preparation per provider finish.
        m_prepDirty = true;
        return;
    }

    const QString filter = m_filterSongs->isChecked() ? QStringLiteral("Songs")
        : m_filterArtists->isChecked()                 ? QStringLiteral("Artists")
        : m_filterPlaylists->isChecked()               ? QStringLiteral("Playlists")
        : m_filterAlbums->isChecked()                  ? QStringLiteral("Albums")
        : m_filterMusicVideos->isChecked()             ? QStringLiteral("MusicVideos")
        : m_filterCovers->isChecked()                  ? QStringLiteral("Covers")
        : m_filterRemixes->isChecked()                 ? QStringLiteral("Remixes")
        : m_filterPodcasts->isChecked()                ? QStringLiteral("Podcasts")
                                                      : QStringLiteral("All");
    const bool originalsOnly = m_originalOnlyCheck && m_originalOnlyCheck->isChecked();
    const quint64 prepGeneration = ++m_prepGeneration;
    const quint64 queryGeneration = m_queryGeneration;
    // Taste feedback snapshot for the pool filter below (queried on the
    // GUI thread; the pool only sees value copies).
    const QSet<QString> tasteHidden =
        m_context.localLibrary.tasteFeedbackKeySet(TasteFeedbackKind::Hide);
    const QSet<QString> tasteBanned =
        m_context.localLibrary.tasteFeedbackKeySet(TasteFeedbackKind::BanArtist);

    // Snapshot the provider results (QVector copies share storage
    // until modified, so this is cheap) and hand the pure merge /
    // dedup / card-data work to the thread pool. Everything here is
    // free functions over value types; no widgets, no QSettings.
    m_prepInFlight = true;
    QThreadPool::globalInstance()->start(
        [this, prepGeneration, queryGeneration, filter, originalsOnly, tasteHidden, tasteBanned,
         spotifyTracks = m_spotifyTracks, remoteTracks = m_remoteTracks,
         variantTracks = m_variantTracks, jamendoTracks = m_jamendoTracks,
         deezerTracks = m_deezerTracks] {
            PreparedResults prepared;
            prepared.filter = filter;

            // Hash-set dedup (was a linear scan with Track::operator==
            // per candidate, O(n^2) over the merged results). Same
            // key and same first-wins order as before.
            QSet<QString> seen;
            auto appendUnique = [&prepared, &seen, &tasteHidden, &tasteBanned](const Track &track) {
                const QString key = trackKey(track);
                if (seen.contains(key) || tasteHidden.contains(key)
                    || tasteBanned.contains(track.artist.simplified().toLower()))
                    return;
                seen.insert(key);
                prepared.mergedTracks.append(track);
            };
            for (const Track &track : spotifyTracks)
                appendUnique(track);
            for (const Track &track : remoteTracks)
                appendUnique(track);
            for (const Track &track : variantTracks)
                appendUnique(track);
            for (const Track &track : jamendoTracks)
                appendUnique(track);
            for (const Track &track : deezerTracks)
                appendUnique(track);

            prepared.displayTracks = prepared.mergedTracks;
            if (originalsOnly) {
                QVector<Track> originals;
                for (const Track &track : prepared.mergedTracks) {
                    if (trackVariantOf(track) == TrackVariant::Original)
                        originals.append(track);
                }

                const auto artistKey = [](const Track &track) {
                    QString artist = track.artist.simplified().toLower();
                    if (artist.endsWith(QStringLiteral("- topic")))
                        artist.chop(8);
                    else if (artist.endsWith(QStringLiteral(" topic")))
                        artist.chop(6);
                    if (artist.endsWith(QStringLiteral("vevo")))
                        artist.chop(4);
                    const int comma = artist.indexOf(QLatin1Char(','));
                    if (comma > 0)
                        artist = artist.left(comma);
                    return artist.simplified();
                };
                QHash<QString, int> bestIndexByKey;
                QVector<Track> deduped;
                for (const Track &track : originals) {
                    const QString key = artistKey(track) + QLatin1Char('|')
                        + originalTrackTitle(track).toLower();
                    const auto it = bestIndexByKey.constFind(key);
                    if (it == bestIndexByKey.constEnd()) {
                        bestIndexByKey.insert(key, deduped.size());
                        deduped.append(track);
                    } else if (isOfficialLabelTrack(track)
                               && !isOfficialLabelTrack(deduped.at(it.value()))) {
                        deduped[it.value()] = track;
                    }
                }
                prepared.displayTracks = deduped;
            }

            // Artists come from catalog metadata (Spotify, Deezer,
            // Jamendo) plus YouTube tracks only when their channel is a
            // real artist channel; cover/remix uploads never count.
            QVector<Track> catalogTracks;
            catalogTracks.reserve(spotifyTracks.size() + deezerTracks.size()
                                  + jamendoTracks.size());
            catalogTracks += spotifyTracks;
            catalogTracks += deezerTracks;
            catalogTracks += jamendoTracks;
            QVector<Track> youtubeOriginals;
            for (const Track &track : remoteTracks) {
                if (trackVariantOf(track) == TrackVariant::Original)
                    youtubeOriginals.append(track);
            }
            for (const SearchArtist &artist : deriveSearchArtists(catalogTracks, youtubeOriginals)) {
                CardData card = artistCardForTrack(artist.tracks.constFirst());
                card.title = artist.name;
                prepared.artistCards.append(card);
                prepared.artistTracks += artist.tracks;
            }

            QSet<QString> albumNames;
            for (const Track &track : prepared.displayTracks) {
                if (!track.album.isEmpty() && !albumNames.contains(track.album.toLower())) {
                    albumNames.insert(track.album.toLower());
                    prepared.albumCards.append(albumCardForTrack(track));
                }
            }

            QMetaObject::invokeMethod(
                this,
                [this, prepGeneration, queryGeneration, prepared] {
                    m_prepInFlight = false;
                    const bool dirty = m_prepDirty;
                    m_prepDirty = false;
                    // Drop superseded work: the query changed (or a
                    // newer preparation started) while this ran.
                    if (prepGeneration == m_prepGeneration
                        && queryGeneration == m_queryGeneration && !m_query.isEmpty())
                        applyResults(prepared);
                    if (dirty && !m_query.isEmpty())
                        prepareResultsAsync();
                },
                Qt::QueuedConnection);
        });
}

void SearchPage::applyResults(const PreparedResults &prepared)
{
    if (!m_resultsLayout)
        return;
    const quint64 applyGeneration = ++m_applyGeneration;
    // Providers finish one by one and each finish rebuilds everything;
    // without this the scroll position snapped back to the top under
    // the user reading results (and on every paged fetchMore).
    const int savedScroll = m_resultsScroll
        ? m_resultsScroll->verticalScrollBar()->value()
        : 0;
    m_statusLabel = nullptr;
    m_searchLoader = nullptr; // deleted by clearLayout below
    clearLayout(m_resultsLayout);

    const QString &filter = prepared.filter;
    const QVector<Track> &displayTracks = prepared.displayTracks;
    const QVector<CardData> &artistCards = prepared.artistCards;
    const QVector<CardData> &albumCards = prepared.albumCards;

    m_context.trackRegistry.remember(prepared.mergedTracks);
    m_context.trackRegistry.remember(prepared.artistTracks);
    for (const Track &track : prepared.mergedTracks)
        m_context.artworkCache.requestArtwork(track);
    for (const Track &track : m_podcastTracks)
        m_context.artworkCache.requestArtwork(track);

    // Secondary sections (carousels, Jamendo/Deezer rails) are built
    // one event-loop turn later (see the tail of this function): the
    // primary songs content paints first and a keystroke typed during
    // a rebuild is processed between the two batches instead of
    // waiting for ~100 extra widgets to be constructed.
    QVector<std::function<void()>> deferredSections;

    auto addCarousel = [this, &deferredSections](const QString &title,
                                                  const QVector<CardData> &cards) {
        if (cards.isEmpty())
            return;
        deferredSections.append([this, title, cards] {
        auto *section = new QWidget(m_resultsContent);
        auto *sectionLayout = new QVBoxLayout(section);
        sectionLayout->setContentsMargins(0, 0, 0, 0);
        sectionLayout->setSpacing(10);
        auto *label = new QLabel(title, section);
        label->setObjectName(QStringLiteral("SectionTitle"));
        sectionLayout->addWidget(label);

        auto *scroll = new QScrollArea(section);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setFixedHeight(208 + Theme::scaled(38));
        auto *container = new QWidget(scroll);
        auto *row = new QHBoxLayout(container);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(12);
        for (const CardData &cardData : cards) {
            auto *card = new MediaCardWidget(m_context, container);
            card->setData(cardData);
            connect(card, &MediaCardWidget::activated, this,
                    [this, cardData] { openCard(m_context, cardData); });
            connect(card, &MediaCardWidget::playRequested, this,
                    [this, cardData] { playCard(m_context, cardData); });
            row->addWidget(card);
        }
        row->addStretch(1);
        scroll->setWidget(container);
        sectionLayout->addWidget(scroll);
        m_resultsLayout->addWidget(section);
        });
    };

    auto makeSongsCard = [this](const QVector<Track> &songs,
                                const QString &headerText, int maxRows = 1000) -> QWidget * {
        auto *card = new QFrame(m_resultsContent);
        card->setObjectName(QStringLiteral("Card"));
        auto *cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(12, 12, 12, 8);
        cardLayout->setSpacing(2);
        auto *header = new QLabel(headerText, card);
        header->setFont(Theme::font(18, QFont::Bold));
        cardLayout->addWidget(header);
        if (songs.isEmpty()) {
            auto *empty = new QLabel(QStringLiteral("No songs matched."), card);
            empty->setObjectName(QStringLiteral("MutedLabel"));
            cardLayout->addWidget(empty);
        }
        const QVector<Track> context = songs;
        for (int i = 0; i < qMin(maxRows, songs.size()); ++i) {
            const Track track = songs.at(i);
            auto *row = new TrackRowWidget(m_context, card);
            row->setTrack(track, i + 1, true, false);
            connect(row, &TrackRowWidget::playRequested, this, [this, context](const Track &t) {
                m_context.playerController.playTrack(t, context);
            });
            cardLayout->addWidget(row);
        }
        return card;
    };

    bool addedAnything = false;

    if (filter == QLatin1String("All")) {
        if (!displayTracks.isEmpty()) {
            auto *rowWidget = new QWidget(m_resultsContent);
            auto *rowLayout = new QHBoxLayout(rowWidget);
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->setSpacing(20);

            CardData top;
            bool hasTop = true;
            if (!displayTracks.isEmpty() && (!m_spotifyTracks.isEmpty() || !m_remoteTracks.isEmpty())) {
                const Track &song = displayTracks.first();
                top.title = song.title;
                top.subtitle = song.artist.isEmpty() ? QStringLiteral("Song") : song.artist;
                top.coverKey = song.coverKey;
                top.color1 = song.color1;
                top.color2 = song.color2;
                top.representative = song;
                top.kind = CardData::Song;
            } else {
                hasTop = false;
            }

            if (hasTop) {
                auto *topCard = new MediaCardWidget(m_context, rowWidget);
                topCard->setFixedCardSize(QSize(272, 330));
                topCard->setData(top);
                connect(topCard, &MediaCardWidget::activated, this, [this, top] { openCard(m_context, top); });
                connect(topCard, &MediaCardWidget::playRequested, this, [this, top] { playCard(m_context, top); });
                rowLayout->addWidget(topCard, 4);
            }
            rowLayout->addWidget(makeSongsCard(displayTracks, QStringLiteral("Songs"), 5), 6);
            m_resultsLayout->addWidget(rowWidget);
            addedAnything = true;

            addCarousel(QStringLiteral("Artists"), artistCards);
            addCarousel(QStringLiteral("Albums"), albumCards);

            const auto addTrackSection = [this, &deferredSections](const QString &heading,
                                                                  const QVector<Track> &tracks) {
                deferredSections.append([this, heading, tracks] {
                auto *section = new QWidget(m_resultsContent);
                auto *sectionLayout = new QVBoxLayout(section);
                sectionLayout->setContentsMargins(0, 0, 0, 0);
                sectionLayout->setSpacing(10);
                auto *label = new QLabel(heading, section);
                label->setObjectName(QStringLiteral("SectionTitle"));
                sectionLayout->addWidget(label);

                auto *scroll = new QScrollArea(section);
                scroll->setWidgetResizable(true);
                scroll->setFrameShape(QFrame::NoFrame);
                scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
                scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
                scroll->setFixedHeight(208 + Theme::scaled(38));
                auto *container = new QWidget(scroll);
                auto *row = new QHBoxLayout(container);
                row->setContentsMargins(0, 0, 0, 0);
                row->setSpacing(12);
                const QVector<Track> context = tracks;
                for (const Track &track : tracks) {
                    CardData card;
                    card.title = track.title;
                    card.subtitle = track.artist;
                    card.coverKey = track.coverKey;
                    card.color1 = track.color1;
                    card.color2 = track.color2;
                    card.representative = track;
                    card.kind = CardData::Song;
                    auto *cardWidget = new MediaCardWidget(m_context, container);
                    cardWidget->setData(card);
                    connect(cardWidget, &MediaCardWidget::activated, this,
                            [this, track, context] {
                                playSectionTrack(track, context);
                            });
                    connect(cardWidget, &MediaCardWidget::playRequested, this,
                            [this, track, context] {
                                playSectionTrack(track, context);
                            });
                    row->addWidget(cardWidget);
                }
                row->addStretch(1);
                scroll->setWidget(container);
                sectionLayout->addWidget(scroll);
                m_resultsLayout->addWidget(section);
                });
            };
            if (!m_jamendoTracks.isEmpty())
                addTrackSection(QStringLiteral("Jamendo (free catalog)"), m_jamendoTracks);
            if (!m_radioTracks.isEmpty())
                addTrackSection(tr("Live radio: radio-browser.info"), m_radioTracks);
            if (!m_deezerTracks.isEmpty())
                addTrackSection(QStringLiteral("Deezer"), m_deezerTracks);
        }
    } else if (filter == QLatin1String("Songs")) {
        if (!displayTracks.isEmpty()) {
            m_resultsLayout->addWidget(makeSongsCard(displayTracks, QStringLiteral("Songs"), 1000));
            addedAnything = true;
        }
    } else if (filter == QLatin1String("MusicVideos") || filter == QLatin1String("Covers")
               || filter == QLatin1String("Remixes")) {
        QVector<Track> scoped;
        for (const Track &track : displayTracks) {
            const TrackVariant variant = trackVariantOf(track);
            const bool matches =
                (filter == QLatin1String("MusicVideos")
                     && (variant == TrackVariant::MusicVideo
                         || variant == TrackVariant::LyricVideo))
                || (filter == QLatin1String("Covers") && variant == TrackVariant::Cover)
                || (filter == QLatin1String("Remixes") && variant == TrackVariant::Remix);
            if (matches)
                scoped.append(track);
        }
        if (!scoped.isEmpty()) {
            const QString heading = filter == QLatin1String("MusicVideos")
                ? QStringLiteral("Music Videos")
                : filter == QLatin1String("Covers") ? QStringLiteral("Covers")
                                                    : QStringLiteral("Remixes");
            m_resultsLayout->addWidget(makeSongsCard(scoped, heading, 1000));
            addedAnything = true;
        }
    } else if (filter == QLatin1String("Podcasts")) {
        if (!m_podcastTracks.isEmpty()) {
            m_resultsLayout->addWidget(makeSongsCard(m_podcastTracks, QStringLiteral("Podcasts"), 1000));
            addedAnything = true;
        }
    } else if (filter == QLatin1String("Artists")) {
        addCarousel(QStringLiteral("Artists"), artistCards);
        addedAnything = !artistCards.isEmpty();
    } else if (filter == QLatin1String("Playlists")) {
        QVector<CardData> playlists;
        addCarousel(QStringLiteral("Playlists"), playlists);
        addedAnything = !playlists.isEmpty();
    } else if (filter == QLatin1String("Albums")) {
        addCarousel(QStringLiteral("Albums"), albumCards);
        addedAnything = !albumCards.isEmpty();
    }

    if (!addedAnything) {
        if (m_searching) {
            // Uiverse bars loader above the status line while a search
            // round is in flight.
            m_searchLoader = new BarsLoaderWidget(m_resultsContent);
            m_resultsLayout->addWidget(m_searchLoader, 0, Qt::AlignCenter);
        }
        auto *empty = new QLabel(
            m_searching ? QStringLiteral("Searching for \"%1\"…").arg(m_query)
                        : QStringLiteral("No results found for \"%1\"").arg(m_query),
            m_resultsContent);
        empty->setFont(Theme::font(17, QFont::DemiBold));
        empty->setAlignment(Qt::AlignCenter);
        empty->setContentsMargins(0, 80, 0, 0);
        m_statusLabel = empty;
        m_resultsLayout->addWidget(empty);
        if (!m_remoteError.isEmpty()) {
            auto *hint = new QLabel(m_remoteError.left(220).simplified(), m_resultsContent);
            hint->setObjectName(QStringLiteral("MutedLabel"));
            hint->setWordWrap(true);
            hint->setAlignment(Qt::AlignCenter);
            hint->setFont(Theme::font(11));
            m_resultsLayout->addWidget(hint);
        }
    }

    const auto restoreScroll = [this, savedScroll] {
        if (savedScroll > 0 && m_resultsScroll) {
            QScrollBar *bar = m_resultsScroll->verticalScrollBar();
            bar->setValue(qMin(savedScroll, bar->maximum()));
        }
    };

    if (deferredSections.isEmpty()) {
        m_resultsLayout->addStretch(1);
        // Deferred: the scrollbar maximum only settles once the new
        // layout activates.
        if (savedScroll > 0)
            QTimer::singleShot(0, this, restoreScroll);
    } else {
        // Build the secondary sections on the next event-loop turn so
        // the primary content (and any keystroke already queued)
        // paints/processes first. The stretch spacer must come after
        // them, and the batch is discarded wholesale if a newer
        // apply (or a cleared query) superseded it meanwhile; its
        // widgets would otherwise land in the new layout.
        QTimer::singleShot(0, this,
                           [this, applyGeneration, deferredSections, restoreScroll] {
                               if (applyGeneration != m_applyGeneration || m_query.isEmpty()
                                   || !m_resultsLayout)
                                   return;
                               for (const auto &buildSection : deferredSections)
                                   buildSection();
                               m_resultsLayout->addStretch(1);
                               QTimer::singleShot(0, this, restoreScroll);
                           });
    }
}
