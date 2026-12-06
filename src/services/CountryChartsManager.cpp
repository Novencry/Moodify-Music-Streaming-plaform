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
#include <QUrlQuery>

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

void CountryChartsManager::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    m_warnedNoKey = false;
}

void CountryChartsManager::setCountry(const QString &country)
{
    const QString trimmed = country.trimmed();
    m_country = trimmed.isEmpty() ? QStringLiteral("philippines") : trimmed;
    refresh();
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
    if (m_tracks.isEmpty())
        refresh();
}

bool CountryChartsManager::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_searchBar && m_searchBar
        && (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress)
        && m_searchBar->text().trimmed().isEmpty()) {
        // Show the full Top 50 immediately; defer so focus/click handling in
        // the line edit finishes first and empty-text check stays accurate.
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
    if (m_apiKey.isEmpty() || m_apiKey == QString::fromLatin1(kPlaceholderApiKey)) {
        if (!m_warnedNoKey) {
            m_warnedNoKey = true;
            qWarning() << "CountryChartsManager: no Last.fm API key set "
                          "(still using the YOUR_LASTFM_API_KEY placeholder); "
                          "country charts are unavailable.";
        }
        return;
    }

    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    // Last.fm geo.getTopTracks:
    //   http://ws.audioscrobbler.com/2.0/?method=geo.getTopTracks
    //       &country={country}&limit=50&api_key={key}&format=json
    // Plain http avoids any OpenSSL dependency; QUrlQuery encodes values.
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("method"), QStringLiteral("geo.getTopTracks"));
    query.addQueryItem(QStringLiteral("country"), m_country);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("50"));
    query.addQueryItem(QStringLiteral("api_key"), m_apiKey);
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));

    QUrl url(QStringLiteral("http://ws.audioscrobbler.com/2.0/"));
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodify/1.0"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    m_reply = m_network->get(request);
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        if (reply)
            parseReply(reply);
    });
}

void CountryChartsManager::parseReply(QNetworkReply *reply)
{
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "CountryChartsManager: Last.fm request failed:"
                   << reply->errorString();
        return;
    }

    const int httpStatus =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus < 200 || httpStatus >= 300) {
        qWarning() << "CountryChartsManager: Last.fm returned HTTP" << httpStatus;
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        qWarning() << "CountryChartsManager: could not parse Last.fm JSON:"
                   << parseError.errorString();
        return;
    }

    const QJsonObject root = document.object();
    if (root.contains(QStringLiteral("error"))) {
        qWarning() << "CountryChartsManager: Last.fm API error"
                   << root.value(QStringLiteral("error")).toInt()
                   << root.value(QStringLiteral("message")).toString();
        return;
    }

    const QJsonArray trackArray =
        root.value(QStringLiteral("tracks")).toObject().value(QStringLiteral("track")).toArray();

    QList<ChartTrack> tracks;
    tracks.reserve(trackArray.size());
    QStringList displayItems;
    displayItems.reserve(trackArray.size());

    for (int i = 0; i < trackArray.size(); ++i) {
        const QJsonObject entry = trackArray.at(i).toObject();
        const QString title = entry.value(QStringLiteral("name")).toString().trimmed();
        if (title.isEmpty())
            continue;

        bool rankOk = false;
        int rank = entry.value(QStringLiteral("@attr"))
                       .toObject()
                       .value(QStringLiteral("rank"))
                       .toString()
                       .toInt(&rankOk);
        if (!rankOk || rank <= 0)
            rank = i + 1;

        ChartTrack track;
        track.rank = rank;
        track.title = title;
        track.artist = entry.value(QStringLiteral("artist"))
                           .toObject()
                           .value(QStringLiteral("name"))
                           .toString()
                           .trimmed();
        tracks.append(track);
        displayItems.append(formatTrack(track));
    }

    m_tracks = tracks;
    m_model->setStringList(displayItems);
    emit chartsUpdated(m_tracks);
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
