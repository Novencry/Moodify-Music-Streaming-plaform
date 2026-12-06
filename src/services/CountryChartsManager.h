#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QCompleter;
class QEvent;
class QGraphicsOpacityEffect;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPropertyAnimation;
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

// Asynchronously fetches a country's Top 50 tracks and offers them through
// a QCompleter bound to a QLineEdit search bar, preceded by the user's
// persistent search history. Typical chart display format:
// "#1  Song Title - Artist".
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
//   charts->setSearchHistory(searchHistory);  // shown above the chart
//   connect(charts, &CountryChartsManager::trackSelected, this,
//           [](const QString &title, const QString &artist) { /* run search */ });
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
    QCompleter *completer() const { return m_completer; }
    QStringListModel *model() const { return m_model; }

    // Search history shown at the top of the dropdown (most recent first).
    // History itself is owned/persisted by SearchPage; this manager only
    // mirrors it into the completer model.
    void setSearchHistory(const QStringList &history);
    QStringList searchHistory() const { return m_history; }

    // (Re)binds the completer to a search bar: installs it on the QLineEdit
    // and shows history + the Top 50 when the empty bar gains focus/clicked.
    // Starts a fetch if no chart is loaded yet.
    void attachToSearchBar(QLineEdit *searchBar);

public slots:
    // (Re)fetches the Top 50 for the current country, asynchronously.
    void refresh();

signals:
    // Emitted after a successful fetch/parse; tracks are ranked 1..50.
    void chartsUpdated(const QList<ChartTrack> &tracks);
    // Emitted when the user picks a chart track from the dropdown.
    // (Picking a history entry just fills the bar with that query.)
    void trackSelected(const QString &title, const QString &artist);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void onCompleterActivated(const QString &displayText);
    void parseReply(QNetworkReply *reply);
    void rebuildModel();
    void setDropdownOpen(bool open);
    static QString formatTrack(const ChartTrack &track);
    static QString storefrontCodeForCountry(const QString &country);

    QNetworkAccessManager *m_network = nullptr;
    QStringListModel *m_model = nullptr;
    QCompleter *m_completer = nullptr;
    QNetworkReply *m_reply = nullptr;
    QLineEdit *m_searchBar = nullptr;
    QList<ChartTrack> m_tracks;
    QStringList m_history;
    QString m_country = QStringLiteral("philippines");
    // When the popup was last dismissed; auto-show is suppressed briefly
    // after a dismissal so Esc / click-back doesn't instantly reopen it.
    qint64 m_lastPopupDismissedMs = 0;
    QGraphicsOpacityEffect *m_popupFade = nullptr;
    QPropertyAnimation *m_popupFadeAnim = nullptr;
};

} // namespace moodify

Q_DECLARE_METATYPE(moodify::ChartTrack)
