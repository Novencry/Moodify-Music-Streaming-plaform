#include "CountryChartsManager.h"

#include <QCompleter>
#include <QEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStringListModel>
#include <QTimer>
#include <QUrl>

namespace moodify {

CountryChartsManager::CountryChartsManager(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
    , m_model(new QStringListModel(this))
    , m_completer(new QCompleter(this))
{
    m_completer->setModel(m_model);
    m_completer->setCompletionMode(QCompleter::PopupCompletion);
    m_completer->setFilterMode(Qt::MatchContains);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_completer->setWrapAround(false);

    connect(m_completer, QOverload<const QString &>::of(&QCompleter::activated), this,
            &CountryChartsManager::onCompleterActivated);
}

CountryChartsManager::~CountryChartsManager()
{
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
    }
}

void CountryChartsManager::setCountry(const QString &country)
{
    const QString trimmed = country.trimmed();
    m_country = trimmed.isEmpty() ? QStringLiteral("philippines") : trimmed;
    refresh();
}

QString CountryChartsManager::storefrontCodeForCountry(const QString &country)
{
    const QString normalized = country.trimmed().toLower();
    if (normalized.size() == 2)
        return normalized;

    static const QHash<QString, QString> codes = {
        {QStringLiteral("philippines"), QStringLiteral("ph")},
        {QStringLiteral("united states"), QStringLiteral("us")},
        {QStringLiteral("usa"), QStringLiteral("us")},
        {QStringLiteral("america"), QStringLiteral("us")},
        {QStringLiteral("united kingdom"), QStringLiteral("gb")},
        {QStringLiteral("uk"), QStringLiteral("gb")},
        {QStringLiteral("japan"), QStringLiteral("jp")},
        {QStringLiteral("south korea"), QStringLiteral("kr")},
        {QStringLiteral("korea"), QStringLiteral("kr")},
        {QStringLiteral("china"), QStringLiteral("cn")},
        {QStringLiteral("taiwan"), QStringLiteral("tw")},
        {QStringLiteral("hong kong"), QStringLiteral("hk")},
        {QStringLiteral("singapore"), QStringLiteral("sg")},
        {QStringLiteral("malaysia"), QStringLiteral("my")},
        {QStringLiteral("indonesia"), QStringLiteral("id")},
        {QStringLiteral("thailand"), QStringLiteral("th")},
        {QStringLiteral("vietnam"), QStringLiteral("vn")},
        {QStringLiteral("india"), QStringLiteral("in")},
        {QStringLiteral("australia"), QStringLiteral("au")},
        {QStringLiteral("canada"), QStringLiteral("ca")},
        {QStringLiteral("germany"), QStringLiteral("de")},
        {QStringLiteral("france"), QStringLiteral("fr")},
        {QStringLiteral("spain"), QStringLiteral("es")},
        {QStringLiteral("italy"), QStringLiteral("it")},
        {QStringLiteral("brazil"), QStringLiteral("br")},
        {QStringLiteral("mexico"), QStringLiteral("mx")},
    };
    return codes.value(normalized, QStringLiteral("ph"));
}

void CountryChartsManager::setSearchHistory(const QStringList &history)
{
    if (m_history == history)
        return;
    m_history = history;
    // Defer: this can be reached from the completer's activated() handler
    // (via trackSelected -> MainWindow -> SearchPage -> historyChanged),
    // while the popup is still being torn down.
    QTimer::singleShot(0, this, [this] { rebuildModel(); });
}

void CountryChartsManager::attachToSearchBar(QLineEdit *searchBar)
{
    if (!searchBar)
        return;
    if (m_searchBar && m_searchBar != searchBar)
        m_searchBar->removeEventFilter(this);
    m_searchBar = searchBar;
    m_searchBar->setCompleter(m_completer);
    m_searchBar->installEventFilter(this);
    rebuildModel();
    if (m_tracks.isEmpty() && !m_reply)
        refresh();
}

bool CountryChartsManager::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_searchBar && m_searchBar
        && (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress)
        && m_searchBar->text().trimmed().isEmpty()) {
        // Show search history + the full Top 50 immediately; defer so
        // focus/click handling in the line edit finishes first.
        QTimer::singleShot(0, this, [this] {
            if (m_searchBar && m_searchBar->text().trimmed().isEmpty()
                && m_completer->model()->rowCount() > 0)
                m_completer->complete();
        });
    }
    return QObject::eventFilter(watched, event);
}

void CountryChartsManager::refresh()
{
    if (m_reply) {
        // Disconnect first so the aborted reply's finished() cannot run
        // our lambda later against a reply that has already been deleted.
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    // Free iTunes Top Songs RSS feed (no API key):
    //   https://itunes.apple.com/{storefront}/rss/topsongs/limit=50/json
    const QString code = storefrontCodeForCountry(m_country);
    const QUrl url(QStringLiteral("https://itunes.apple.com/%1/rss/topsongs/limit=50/json")
                       .arg(code));

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodify/1.0"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply *reply = m_network->get(request);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (m_reply == reply)
            m_reply = nullptr;
        parseReply(reply);
    });
}

void CountryChartsManager::parseReply(QNetworkReply *reply)
{
    reply->deleteLater();

    if (reply->error() == QNetworkReply::OperationCanceledError)
        return; // superseded by a newer refresh(); not an error
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "CountryChartsManager: iTunes chart request failed:"
                   << reply->errorString();
        return;
    }

    const int httpStatus =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus < 200 || httpStatus >= 300) {
        qWarning() << "CountryChartsManager: iTunes returned HTTP" << httpStatus;
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        qWarning() << "CountryChartsManager: could not parse iTunes chart JSON:"
                   << parseError.errorString();
        return;
    }

    // iTunes RSS JSON shape: { "feed": { "entry": [ {...}, ... ] } } in
    // chart order (rank = position + 1). Each entry carries
    // "im:name" -> { "label": title } and "im:artist" -> { "label": artist }.
    const QJsonArray entries =
        document.object()
            .value(QStringLiteral("feed"))
            .toObject()
            .value(QStringLiteral("entry"))
            .toArray();

    QList<ChartTrack> tracks;
    tracks.reserve(entries.size());

    for (int i = 0; i < entries.size(); ++i) {
        const QJsonObject entry = entries.at(i).toObject();
        const QString title = entry.value(QStringLiteral("im:name"))
                                  .toObject()
                                  .value(QStringLiteral("label"))
                                  .toString()
                                  .trimmed();
        if (title.isEmpty())
            continue;

        ChartTrack track;
        track.rank = i + 1;
        track.title = title;
        track.artist = entry.value(QStringLiteral("im:artist"))
                             .toObject()
                             .value(QStringLiteral("label"))
                             .toString()
                             .trimmed();
        tracks.append(track);
    }

    m_tracks = tracks;
    rebuildModel();
    qInfo() << "CountryChartsManager: loaded" << tracks.size()
            << "iTunes chart tracks for" << m_country;
    emit chartsUpdated(m_tracks);
}

void CountryChartsManager::rebuildModel()
{
    // Search history first (plain queries, so the completer's default
    // activation fills the bar with a runnable search), then the chart.
    QStringList items = m_history;
    items.reserve(m_history.size() + m_tracks.size());
    for (const ChartTrack &track : m_tracks)
        items.append(formatTrack(track));
    m_model->setStringList(items);
}

void CountryChartsManager::onCompleterActivated(const QString &displayText)
{
    for (const ChartTrack &track : m_tracks) {
        if (formatTrack(track) != displayText)
            continue;
        if (m_searchBar) {
            // Replace the "#12  Title - Artist" display string with the
            // clean query the search page expects.
            m_searchBar->setText(track.artist.isEmpty()
                                     ? track.title
                                     : track.title + QStringLiteral(" - ") + track.artist);
        }
        emit trackSelected(track.title, track.artist);
        return;
    }
    // History entries fall through: QCompleter's default activation fills
    // the bar with the query text, which runs the search. MainWindow then
    // records it via SearchPage (historyChanged -> setSearchHistory).
}

QString CountryChartsManager::formatTrack(const ChartTrack &track)
{
    // e.g. "#1  Song Title - Artist Name" ("#1  Song Title" without artist)
    QString text = QStringLiteral("#%1  ").arg(track.rank) + track.title;
    if (!track.artist.isEmpty())
        text += QStringLiteral(" - ") + track.artist;
    return text;
}

} // namespace moodify
