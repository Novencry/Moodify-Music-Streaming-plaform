#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

class QEvent;
class QListView;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QStringListModel;

namespace moodify {

// One row of a country's Top 50 chart.
struct ChartTrack
{
    int rank = 0;
    QString title;
    QString artist;
    QString artworkUrl; // largest iTunes entry image, when available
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
// The popup here shows only on focus/click into the empty bar, hides
// when text is typed or the bar moves/resizes, and starts with no
// selection so Enter always submits what was typed.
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
    QWidget *popup() const { return m_popup.data(); }
    QListView *popupList() const { return m_popupList; }
    QStringListModel *model() const { return m_model; }

    // Search history shown in the dropdown (most recent first).
    // History itself is owned/persisted by SearchPage; this manager only
    // mirrors it into the popup model.
    void setSearchHistory(const QStringList &history);
    QStringList searchHistory() const { return m_history; }

    // (Re)binds the history popup to a search bar: shows history when
    // the empty bar gains focus or is clicked. Starts a chart fetch if
    // no chart is loaded yet.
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
    void activateEntry(const QString &text);
    static QString formatTrack(const ChartTrack &track);
    static QString storefrontCodeForCountry(const QString &country);

    QNetworkAccessManager *m_network = nullptr;
    QStringListModel *m_model = nullptr;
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
