#pragma once

#include "MediaCardWidget.h"
#include "Track.h"

#include <QHash>
#include <QVector>
#include <QWidget>

class BarsLoaderWidget;
class BrowseTile;
class QLabel;
class QCheckBox;
class QGridLayout;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;
namespace moodify {
struct AppContext;
class YtDlp;
}




class SearchPage : public QWidget
{
    Q_OBJECT
public:
    explicit SearchPage(moodify::AppContext &context, QWidget *parent = nullptr);

    void setQuery(const QString &query);
    QString query() const { return m_query; }

    // Persistent search history (QSettings "moodify/searchHistory",
    // most-recent-first, de-duplicated, capped). This page owns the store;
    // MainWindow forwards historyChanged() to the search-bar completer.
    void recordSearch(const QString &query);
    void clearSearchHistory();
    QStringList searchHistory() const { return m_searchHistory; }

signals:
    void searchRequested(const QString &query);
    void historyChanged(const QStringList &history);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void buildDefaultView();
    void buildResultsView();
    void refreshRecentSearches();
    void saveSearchHistory() const;
    void relayoutTiles();
    // Results are prepared off the GUI thread (merge/dedup/card data
    // in prepareResultsAsync) and only widget construction happens
    // in applyResults(). scheduleRebuild() coalesces provider
    // finishes through the 120 ms timer before preparing.
    struct PreparedResults {
        QVector<Track> mergedTracks; // unique across providers, pre-filter
        QVector<Track> displayTracks; // after "Originals only" dedup
        QVector<CardData> artistCards;
        QVector<Track> artistTracks; // registry feed so artist cards open a populated page
        QVector<CardData> albumCards;
        QString filter;
    };
    void prepareResultsAsync();
    void applyResults(const PreparedResults &prepared);
    void scheduleRebuild();
    // Plays a section-card track; radio stations also register their
    // listen with radio-browser.info (its click-count etiquette).
    void playSectionTrack(const Track &track, const QVector<Track> &context);
    // Per-provider search-result cache (successes only), keyed by
    // provider + limit + query: retyping a recent query reuses the last
    // results instead of respawning yt-dlp and re-querying every provider.
    const QVector<Track> *cachedProviderResult(const QString &key) const;
    void storeProviderResult(const QString &key, const QVector<Track> &tracks);
    void clearLayout(QVBoxLayout *layout);
    void fetchMoreResults();
    void fetchVariantResults(int filterId);

    moodify::AppContext &m_context;
    QWidget *m_defaultView = nullptr;
    QWidget *m_resultsView = nullptr;
    QWidget *m_recentRow = nullptr;
    QGridLayout *m_recentChipsLayout = nullptr;
    QStringList m_searchHistory;
    QGridLayout *m_tileGrid = nullptr;
    QVector<BrowseTile *> m_tiles;
    int m_tileColumns = 0;
    QWidget *m_resultsContent = nullptr;
    QVBoxLayout *m_resultsLayout = nullptr;
    QPushButton *m_filterAll = nullptr;
    QPushButton *m_filterSongs = nullptr;
    QPushButton *m_filterArtists = nullptr;
    QPushButton *m_filterPlaylists = nullptr;
    QPushButton *m_filterAlbums = nullptr;
    QPushButton *m_filterMusicVideos = nullptr;
    QPushButton *m_filterCovers = nullptr;
    QPushButton *m_filterRemixes = nullptr;
    QPushButton *m_filterPodcasts = nullptr;
    QCheckBox *m_originalOnlyCheck = nullptr;
    QScrollArea *m_resultsScroll = nullptr;
    // The "Searching…/No results" label created by applyResults().
    // Kept so setQuery() can retarget it while typing instead of
    // rebuilding the whole results tree per keystroke. Reset whenever
    // applyResults() clears the layout.
    QLabel *m_statusLabel = nullptr;
    BarsLoaderWidget *m_searchLoader = nullptr;
    moodify::YtDlp *m_variantSearcher = nullptr;
    int m_activeFilterId = 0;
    int m_pendingVariantKind = -1;
    QString m_variantQuery;
    QString m_podcastQuery;
    int m_remoteLimit = 12;
    int m_spotifyLimit = 10;
    int m_jamendoLimit = 15;
    int m_deezerLimit = 20;
    bool m_fetchingMore = false;
    QTimer *m_debounce = nullptr;
    QTimer *m_historyTimer = nullptr;
    QTimer *m_rebuildTimer = nullptr;
    QVector<Track> m_remoteTracks;
    QVector<Track> m_spotifyTracks;
    QVector<Track> m_jamendoTracks;
    QVector<Track> m_radioTracks;
    QVector<Track> m_deezerTracks;
    QVector<Track> m_variantTracks;
    QVector<Track> m_podcastTracks;
    QString m_jamendoQuery;
    QString m_radioQuery;
    QString m_deezerQuery;
    QString m_remoteQuery;
    QString m_spotifyQuery;
    QString m_remoteError;
    bool m_searching = false;
    QHash<QString, QVector<Track>> m_providerCache;
    QStringList m_providerCacheOrder;
    QString m_query;
    // Async-prepare bookkeeping: m_queryGeneration changes on every
    // query edit (a prepared snapshot for an older query is dropped),
    // m_prepGeneration identifies the latest started preparation,
    // m_applyGeneration identifies the latest applied rebuild (a
    // deferred section batch from an older apply is discarded), and
    // m_prepDirty records "providers finished again while a prep was
    // in flight — rerun once it lands" instead of queueing unbounded
    // duplicate preparations.
    quint64 m_queryGeneration = 0;
    quint64 m_prepGeneration = 0;
    quint64 m_applyGeneration = 0;
    bool m_prepInFlight = false;
    bool m_prepDirty = false;
};
