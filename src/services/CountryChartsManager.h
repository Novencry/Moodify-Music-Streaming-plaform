#pragma once

#include <QList>
#include <QObject>
#include <QString>

class QCompleter;
class QEvent;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QStringListModel;

namespace moodify {

// One row of a Last.fm geo.getTopTracks chart.
struct ChartTrack
{
    int rank = 0;
    QString title;
    QString artist;
};

// Asynchronously fetches a country's Top 50 tracks from the Last.fm API
// (geo.getTopTracks) and offers them through a QCompleter bound to a
// QLineEdit search bar. Typical display format: "#1  Song Title - Artist".
//
// Quick start (also see the constructor/MainWindow wiring):
//   auto *charts = new CountryChartsManager(this);
//   charts->setApiKey("...");            // or QSettings "moodify/lastfm/apiKey"
//   charts->setCountry("philippines");   // default; also triggers the fetch
//   charts->attachToSearchBar(searchBar);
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
    // Placeholder shipped in source. Replace per deployment with setApiKey()
    // (Moodify reads QSettings "moodify/lastfm/apiKey"); while this value is
    // in effect no request is made and a single warning is logged.
    static constexpr const char *kPlaceholderApiKey = "YOUR_LASTFM_API_KEY";

    explicit CountryChartsManager(QObject *parent = nullptr);
    ~CountryChartsManager() override;

    void setApiKey(const QString &apiKey);
    QString apiKey() const { return m_apiKey; }

    // Sets the country (empty resets to "philippines") and refreshes.
    void setCountry(const QString &country);
    QString country() const { return m_country; }

    QList<ChartTrack> tracks() const { return m_tracks; }
    QCompleter *completer() const { return m_completer; }
    QStringListModel *model() const { return m_model; }

    // (Re)binds the completer to a search bar: installs it on the QLineEdit,
    // shows the full Top 50 when the empty bar gains focus / is clicked,
    // and rewrites the bar text to "Title - Artist" on selection.
    // Starts a fetch if no chart is loaded yet.
    void attachToSearchBar(QLineEdit *searchBar);

public slots:
    // (Re)fetches the Top 50 for the current country, asynchronously.
    // No-op (with a one-time qWarning) while no real API key is set.
    void refresh();

signals:
    // Emitted after a successful fetch/parse; tracks are ranked 1..50.
    void chartsUpdated(const QList<ChartTrack> &tracks);
    // Emitted when the user picks a suggestion from the dropdown.
    void trackSelected(const QString &title, const QString &artist);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void onCompleterActivated(const QString &displayText);
    void parseReply(QNetworkReply *reply);
    static QString formatTrack(const ChartTrack &track);

    QNetworkAccessManager *m_network = nullptr;
    QStringListModel *m_model = nullptr;
    QCompleter *m_completer = nullptr;
    QNetworkReply *m_reply = nullptr;
    QLineEdit *m_searchBar = nullptr;
    QList<ChartTrack> m_tracks;
    QString m_country = QStringLiteral("philippines");
    QString m_apiKey = QString::fromLatin1(kPlaceholderApiKey);
    bool m_warnedNoKey = false;
};

} // namespace moodify

Q_DECLARE_METATYPE(moodify::ChartTrack)
