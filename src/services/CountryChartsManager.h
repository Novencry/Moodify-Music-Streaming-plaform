#pragma once

#include "Track.h"

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QAbstractItemModel;
class QEvent;
class QListView;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace moodify {

// One row of a country's Top 50 chart.
struct ChartTrack
{
    int rank = 0;
    QString title;
    QString artist;
    QString artworkUrl; // largest iTunes entry image, when available
};

// One row of the search-bar dropdown: a history entry, a remote text
// suggestion, or a recommended item (song/artist/album) returned by
// YouTube Music's get_search_suggestions endpoint — the PC port of
// Android's OnlineSearchSuggestionViewModel rows. `text` is the main
// line, `subtext` the muted second line (songs/artists/albums),
// `queryText` the bar text an activation installs for the non-song
// kinds, and `track` the playable payload for songs.
struct SuggestionEntry
{
    enum class Kind { History, Query, Song, Artist, Album };
    Kind kind = Kind::Query;
    QString text;
    QString subtext;
    QString queryText;
    Track track;
};

// Asynchronously fetches a country's Top 50 tracks. The chart itself is
// shown on the home page (chartsUpdated); this manager also owns the
// global search bar's history dropdown: a custom frosted-glass popup
// (flush-mounted under the search pill) listing the user's persistent
// search history. A hand-rolled popup replaces the old QCompleter,
// whose automatic completion fought the user in several ways:
//   * it reopened on its own after Esc/selection (focus returning to
//     the bar retriggered it) unless a cooldown hack suppressed it;
//   * it popped up while typing/clearing, resizing on every keystroke
//     and covering the results being typed for;
//   * Enter activated the highlighted history entry instead of
//     submitting the typed query;
//   * its popup could not be painted as real translucent frosted glass
//     (and the permanent opacity effect used for its fade-in worked
//     only on the very first show).
// The popup shows on focus/click into the empty bar (full history),
// and — Android parity (OnlineSearchSuggestionViewModel) — stays up
// while typing: matching history (at most three), then remote text
// suggestions and recommended songs/artists/albums from YouTube
// Music's get_search_suggestions endpoint, fetched debounced and
// generation-guarded so a slow stale response can never overwrite a
// fresher query's rows. It hides when the bar moves/resizes or loses
// focus, starts with no selection so Enter always submits what was
// typed, and Escape dismisses it for the exact current text.
//
// Data source: the free iTunes Top Songs RSS JSON feed
// (https://itunes.apple.com/{storefront}/rss/topsongs/limit=50/json).
// No API key is required (Last.fm's API is no longer free). The country may
// be given as a name ("philippines", default) or a 2-letter storefront
// code ("ph"); common names are mapped automatically.
//
// Quick start (also see the MainWindow wiring):
//   auto *charts = new CountryChartsManager(this);
//   charts->setCountry("philippines");   // default; also triggers the fetch
//   charts->attachToSearchBar(searchBar);
//   charts->setSearchHistory(searchHistory);
//   connect(charts, &CountryChartsManager::chartsUpdated, ...);
//
// Build note: make sure the Widgets and Network components are available:
//   find_package(Qt6 REQUIRED COMPONENTS Widgets Network)   // CMake
//   QT += widgets network                                   // qmake
class CountryChartsManager : public QObject
{
    Q_OBJECT
public:
    explicit CountryChartsManager(QObject *parent = nullptr);
    ~CountryChartsManager() override;

    // Sets the country (name or 2-letter code; empty resets to
    // "philippines") and refreshes the chart.
    void setCountry(const QString &country);
    QString country() const { return m_country; }

    QList<ChartTrack> tracks() const { return m_tracks; }
    quint64 suggestionGeneration() const { return m_suggestionGeneration; }
    QWidget *popup() const { return m_popup.data(); }
    QListView *popupList() const { return m_popupList; }
    QAbstractItemModel *model() const { return m_model; }

    // Pure parser for a get_search_suggestions response payload:
    // section rows of searchSuggestionRenderer become text queries,
    // musicResponsiveListItemRenderer rows become song/artist/album
    // entries (same classification as Android's SearchSuggestionPage:
    // watch-endpoint rows are songs, MUSIC_PAGE_TYPE_ARTIST/ALBUM
    // browse rows are artists/albums, everything else is dropped).
    // Returns false when the payload is not a JSON object. Exposed
    // for tests; the fetch path below is the only production caller.
    static bool parseSearchSuggestions(const QByteArray &payload,
                                       QStringList *queries,
                                       QList<SuggestionEntry> *items);

    // Search history shown in the dropdown (most recent first).
    // History itself is owned/persisted by SearchPage; this manager only
    // mirrors it into the popup model.
    void setSearchHistory(const QStringList &history);
    QStringList searchHistory() const { return m_history; }

    // (Re)binds the suggestions popup to a search bar: shows history
    // when the empty bar gains focus or is clicked, and remote
    // suggestions while typing. Starts a chart fetch if no chart is
    // loaded yet.
    void attachToSearchBar(QLineEdit *searchBar);

public slots:
    // (Re)fetches the Top 50 for the current country, asynchronously.
    void refresh();

signals:
    // Emitted after a successful fetch/parse; tracks are ranked 1..50.
    void chartsUpdated(const QList<ChartTrack> &tracks);
    // Kept for API compatibility. Chart tracks are no longer offered in
    // the search dropdown (they live on the home page), so this is not
    // currently emitted.
    void trackSelected(const QString &title, const QString &artist);
    // A recommended song row was activated: play `track` with `queue`
    // (all recommended songs for the query, in order) as its context,
    // mirroring Android tapping a suggestion item.
    void suggestionTrackSelected(const Track &track, const QVector<Track> &queue);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void parseReply(QNetworkReply *reply);
    void rebuildModel();
    void rebuildPopupEntries();
    void setDropdownOpen(bool open);
    void movePopupSelection(int delta);
    void showPopup();
    void hidePopup();
    void activateRow(int row);
    // Generation-guarded remote fetch (debounced by the caller):
    // bumps m_suggestionGeneration, aborts the previous reply, and
    // drops the response on arrival when a newer query superseded it.
    void fetchSuggestions(const QString &query);
    // Bumps the generation and aborts the in-flight reply so a late
    // payload can no longer reopen the popup.
    void retireSuggestionReply();
    // Clearing the bar or submitting: stops the debounce and retires
    // the in-flight reply.
    void cancelSuggestionFetch();
    void scheduleSuggestionFetch(const QString &query);
    // True when the popup may show/update for the current bar text:
    // the bar has focus and the text is not the exact text the popup
    // was last dismissed with (Escape / picking an entry).
    bool suggestionsAllowed() const;
    bool dismissedForCurrentText() const;
    int popupHeight() const;
    void applyPopupMask();
    void updatePopupGeometry();
    static QString formatTrack(const ChartTrack &track);
    static QString storefrontCodeForCountry(const QString &country);

    QNetworkAccessManager *m_network = nullptr;
    QAbstractItemModel *m_model = nullptr;
    QList<SuggestionEntry> m_entries;
    // Remote typing suggestions (YouTube Music get_search_suggestions).
    // Results are stored for exactly one query (m_remoteQuery); rows
    // are only merged while the bar still shows that query, mirroring
    // Android dropping superseded flatMapLatest emissions.
    QNetworkReply *m_suggestionReply = nullptr;
    QTimer *m_suggestionDebounce = nullptr;
    quint64 m_suggestionGeneration = 0;
    QString m_remoteQuery;
    QStringList m_remoteQueries;
    QList<SuggestionEntry> m_remoteItems;
    // QPointer: the popup is parented to the search bar's window
    // (an overlay panel, not a separate top-level window), so the
    // window may destroy it before this manager during teardown.
    QPointer<QWidget> m_popup;
    QListView *m_popupList = nullptr;
    QNetworkReply *m_reply = nullptr;
    QLineEdit *m_searchBar = nullptr;
    QList<ChartTrack> m_tracks;
    QStringList m_history;
    QString m_country = QStringLiteral("philippines");
    // Bar text at the last dismissal. While the bar still shows exactly
    // this text the popup stays closed; any edit (or a fresh
    // focus/click, which clears it) re-arms it. This replaces the old
    // time-based cooldown that fought QCompleter's auto-show.
    QString m_dismissedText;
    bool m_hasDismissedText = false;
    // When the popup was last hidden.
    qint64 m_lastDismissedMs = 0;
    // Set on Hide, cleared at the end of the same event-loop turn. The
    // press that dismissed the popup (clicking back into the bar) is
    // delivered later in that same turn and must be consumed so it
    // doesn't reopen instantly — but only that press: a later click
    // opens immediately. (The previous 700 ms cooldown ate the first
    // reopen click, forcing a double-click.)
    bool m_dismissedThisTurn = false;
    // Set when the dismissing press is consumed; the FocusIn deferred
    // check scheduled by that same press observes and clears it.
    bool m_togglePressConsumed = false;
    // Incremented on every Hide. Deferred opens capture the count at
    // schedule time and abort if a dismissal intervened — covers the
    // ordering where the toggle press reaches the bar (and schedules
    // an open) BEFORE Qt auto-hides the popup for that same press.
    quint64 m_dismissCount = 0;
};

} // namespace moodify

Q_DECLARE_METATYPE(moodify::ChartTrack)
