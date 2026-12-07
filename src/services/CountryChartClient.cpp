#include "CountryChartClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>



namespace moodify {
namespace {

QNetworkRequest makeRequest(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0 (Windows)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);
    return request;
}

QString labelOf(const QJsonObject &object, const QString &key)
{
    return object.value(key).toObject().value(QStringLiteral("label")).toString().trimmed();
}



QString largestArtwork(const QJsonArray &images)
{
    QString bestUrl;
    int bestHeight = -1;
    for (const QJsonValue &value : images) {
        const QJsonObject image = value.toObject();
        const int height = image.value(QStringLiteral("attributes"))
                               .toObject()
                               .value(QStringLiteral("height"))
                               .toString()
                               .toInt();
        if (height >= bestHeight) {
            bestHeight = height;
            bestUrl = image.value(QStringLiteral("label")).toString();
        }
    }
    return bestUrl.replace(QStringLiteral("170x170bb"), QStringLiteral("600x600bb"));
}

QString countryNameForCode(const QString &code)
{
    const QLocale locale(QStringLiteral("en_%1").arg(code.toUpper()));
    const QString name = locale.nativeTerritoryName().trimmed();
    return name.isEmpty() ? code.toUpper() : name;
}

bool isCountryCode(const QString &text)
{
    if (text.size() != 2)
        return false;
    for (const QChar ch : text) {
        if (!ch.isLetter())
            return false;
    }
    return true;
}

}

CountryChartClient::CountryChartClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
}

void CountryChartClient::fetchTopSongs()
{
    if (m_loading)
        return;
    if (m_loaded) {
        emit topSongsLoaded(m_cachedTracks, m_cachedHeading, m_cachedCountrySpecific);
        return;
    }
    if (!m_network) {
        emit chartFailed(QStringLiteral("Network manager unavailable."));
        return;
    }

    m_loading = true;
    ++m_generation;
    detectCountry();
}

void CountryChartClient::detectCountry()
{
    const quint64 generation = m_generation;
    QNetworkReply *reply =
        m_network->get(makeRequest(QUrl(QStringLiteral("https://api.country.is/"))));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        if (generation == m_generation)
            onCountryReply(reply);
        reply->deleteLater();
    });
}

void CountryChartClient::onCountryReply(QNetworkReply *reply)
{
    QString code;
    if (reply->error() == QNetworkReply::NoError) {
        const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
        if (document.isObject())
            code = document.object().value(QStringLiteral("country")).toString().trimmed();
    }

    if (!isCountryCode(code))
        code = fallbackCountryCode();
    m_countryCode = code.toUpper();
    qInfo() << "Country chart: detected country" << m_countryCode;

    if (isCountryCode(m_countryCode))
        fetchAppleChart(m_countryCode);
    else
        fetchDeezerChart();
}

void CountryChartClient::fetchAppleChart(const QString &countryCode)
{
    const QUrl url(QStringLiteral("https://itunes.apple.com/%1/rss/topsongs/limit=20/json")
                       .arg(countryCode.toLower()));
    const quint64 generation = m_generation;
    QNetworkReply *reply = m_network->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        if (generation == m_generation)
            onAppleReply(reply);
        reply->deleteLater();
    });
}

void CountryChartClient::onAppleReply(QNetworkReply *reply)
{
    QVector<Track> tracks;
    if (reply->error() == QNetworkReply::NoError) {
        const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
        const QJsonArray entries = document.object()
                                       .value(QStringLiteral("feed"))
                                       .toObject()
                                       .value(QStringLiteral("entry"))
                                       .toArray();
        for (const QJsonValue &value : entries) {
            const QJsonObject entry = value.toObject();
            Track track;


            track.source = TrackSource::Spotify;
            track.title = labelOf(entry, QStringLiteral("im:name"));
            track.artist = labelOf(entry, QStringLiteral("im:artist"));
            track.album = entry.value(QStringLiteral("im:collection"))
                              .toObject()
                              .value(QStringLiteral("im:name"))
                              .toObject()
                              .value(QStringLiteral("label"))
                              .toString()
                              .trimmed();
            track.genre = entry.value(QStringLiteral("category"))
                              .toObject()
                              .value(QStringLiteral("attributes"))
                              .toObject()
                              .value(QStringLiteral("term"))
                              .toString()
                              .trimmed();
            track.artworkUrl = largestArtwork(
                entry.value(QStringLiteral("im:image")).toArray());
            if (!track.title.isEmpty())
                tracks.append(track);
        }
    }

    if (tracks.isEmpty()) {
        qWarning() << "Country chart: Apple chart for" << m_countryCode
                   << "unavailable, falling back to the global chart";
        fetchDeezerChart();
        return;
    }

    finishLoading(tracks,
                  tr("Top songs in %1").arg(countryNameForCode(m_countryCode)), true);
}

void CountryChartClient::fetchDeezerChart()
{
    const quint64 generation = m_generation;
    QNetworkReply *reply = m_network->get(
        makeRequest(QUrl(QStringLiteral("https://api.deezer.com/chart/0/tracks?limit=20"))));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        if (generation == m_generation)
            onDeezerReply(reply);
        reply->deleteLater();
    });
}

void CountryChartClient::onDeezerReply(QNetworkReply *reply)
{
    QVector<Track> tracks;
    if (reply->error() == QNetworkReply::NoError) {
        const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
        const QJsonArray data = document.object().value(QStringLiteral("data")).toArray();
        for (const QJsonValue &value : data) {
            const QJsonObject item = value.toObject();
            const QJsonObject album = item.value(QStringLiteral("album")).toObject();
            Track track;
            track.source = TrackSource::Spotify;
            track.title = item.value(QStringLiteral("title")).toString().trimmed();
            track.artist = item.value(QStringLiteral("artist"))
                               .toObject()
                               .value(QStringLiteral("name"))
                               .toString()
                               .trimmed();
            track.album = album.value(QStringLiteral("title")).toString().trimmed();
            track.durationSec = item.value(QStringLiteral("duration")).toInt();
            track.explicitFlag = item.value(QStringLiteral("explicit_lyrics")).toBool();
            track.artworkUrl = album.value(QStringLiteral("cover_medium")).toString()
                                     .replace(QStringLiteral("250x250-000000-80-0-0.jpg"),
                                              QStringLiteral("500x500-000000-80-0-0.jpg"));
            if (!track.title.isEmpty())
                tracks.append(track);
        }
    }

    if (tracks.isEmpty()) {
        fail(reply->error() == QNetworkReply::NoError
                 ? QStringLiteral("The country chart returned no songs.")
                 : reply->errorString());
        return;
    }

    finishLoading(tracks, tr("Top songs right now"), false);
}

void CountryChartClient::finishLoading(const QVector<Track> &tracks, const QString &heading,
                                       bool countrySpecific)
{
    m_loading = false;
    m_loaded = true;
    m_cachedTracks = tracks;
    m_cachedHeading = heading;
    m_cachedCountrySpecific = countrySpecific;
    qInfo() << "Country chart loaded:" << tracks.size() << "songs -" << heading;
    emit topSongsLoaded(tracks, heading, countrySpecific);
}

void CountryChartClient::fail(const QString &error)
{
    m_loading = false;
    qWarning() << "Country chart failed:" << error;
    emit chartFailed(error);
}

QString CountryChartClient::fallbackCountryCode() const
{

    const QString name = QLocale::system().name();
    const int separator = name.lastIndexOf(QLatin1Char('_'));
    if (separator >= 0) {
        const QString code = name.mid(separator + 1).toUpper();
        if (isCountryCode(code))
            return code;
    }
    return QStringLiteral("US");
}

} // namespace moodify

