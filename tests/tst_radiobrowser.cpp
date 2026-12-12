#include "RadioBrowserClient.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QtTest>

using namespace moodify;

namespace {

class CountingNam : public QNetworkAccessManager
{
public:
    QStringList requested;

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request,
                                 QIODevice *outgoing) override
    {
        requested.append(request.url().toString());
        return QNetworkAccessManager::createRequest(op, QNetworkRequest(QUrl()), outgoing);
    }
};

QByteArray station(const QString &uuid, const QString &name, const QString &stream,
                   const QString &favicon = QString())
{
    return QStringLiteral("{\"stationuuid\":\"%1\",\"name\":\"%2\",\"url_resolved\":\"%3\","
                          "\"favicon\":\"%4\"}")
        .arg(uuid, name, stream, favicon)
        .toUtf8();
}

const QString kUuid1 = QStringLiteral("11111111-1111-1111-1111-111111111111");
const QString kUuid2 = QStringLiteral("22222222-2222-2222-2222-222222222222");
const QString kUuid3 = QStringLiteral("33333333-3333-3333-3333-333333333333");

} // namespace

class TestRadioBrowser : public QObject
{
    Q_OBJECT

private slots:
    void parsesStationsIntoPlayableTracks()
    {
        const QByteArray payload =
            "["
            "{\"stationuuid\":\"11111111-1111-1111-1111-111111111111\",\"name\":\"Jazz FM\","
            "\"url_resolved\":\"https://stream.example/jazz\","
            "\"url\":\"https://stream.example/jazz-alt\",\"country\":\"United Kingdom\","
            "\"tags\":\"jazz,smooth\",\"favicon\":\"https://img.example/jazz.png\",\"votes\":120},"
            "{\"stationuuid\":\"22222222-2222-2222-2222-222222222222\",\"name\":\"No Country FM\","
            "\"url\":\"\",\"url_resolved\":\"\","
            "\"country\":\"\",\"tags\":\"rock\",\"favicon\":\"\"},"
            "{\"stationuuid\":\"\",\"name\":\"No UUID\",\"url_resolved\":\"https://stream.example/x\"},"
            "{\"stationuuid\":\"33333333-3333-3333-3333-333333333333\",\"name\":\"Fallback URL\","
            "\"url_resolved\":\"\","
            "\"url\":\"http://stream.example:8000/live\",\"country\":\"\",\"tags\":\"\",\"favicon\":\"\"}"
            "]";

        const QVector<Track> tracks = RadioBrowserClient::parseStations(payload);
        // Stations without a uuid or any http stream URL are dropped.
        QCOMPARE(tracks.size(), 2);

        QCOMPARE(tracks.at(0).id, QStringLiteral("radiobrowser:%1").arg(kUuid1));
        QCOMPARE(tracks.at(0).title, QStringLiteral("Jazz FM"));
        QCOMPARE(tracks.at(0).artist, QStringLiteral("United Kingdom"));
        QCOMPARE(tracks.at(0).genre, QStringLiteral("jazz"));
        QCOMPARE(tracks.at(0).localFile, QStringLiteral("https://stream.example/jazz"));
        QCOMPARE(tracks.at(0).artworkUrl, QStringLiteral("https://img.example/jazz.png"));
        QCOMPARE(tracks.at(0).durationSec, 0); // live

        // url_resolved empty -> plain url is used; no country -> tag.
        QCOMPARE(tracks.at(1).localFile, QStringLiteral("http://stream.example:8000/live"));
    }

    void rejectsGarbage()
    {
        QVERIFY(RadioBrowserClient::parseStations(QByteArray()).isEmpty());
        QVERIFY(RadioBrowserClient::parseStations(QByteArrayLiteral("not json")).isEmpty());
        QVERIFY(RadioBrowserClient::parseStations(QByteArrayLiteral("{\"a\":1}")).isEmpty());
    }

    void rejectsNonHttpStreamUrls()
    {
        const QByteArray payload = "["
            + station(kUuid1, QStringLiteral("Bad Scheme"), QStringLiteral("httpx://stream.example/a"))
            + "," + station(kUuid2, QStringLiteral("File"), QStringLiteral("file:///C:/secret.mp3"))
            + "," + station(kUuid3, QStringLiteral("No Host"), QStringLiteral("http:///live"))
            + "]";
        QVERIFY(RadioBrowserClient::parseStations(payload).isEmpty());
    }

    void rejectsOverlongStreamUrl()
    {
        const QString longUrl =
            QStringLiteral("https://stream.example/") + QString(2100, QLatin1Char('a'));
        const QByteArray payload =
            "[" + station(kUuid1, QStringLiteral("Long"), longUrl) + "]";
        QVERIFY(RadioBrowserClient::parseStations(payload).isEmpty());
    }

    void skipsStationsWithBadUuid()
    {
        const QString stream = QStringLiteral("https://stream.example/live");
        const QByteArray payload = "["
            + station(QStringLiteral("../../admin"), QStringLiteral("Traversal"), stream)
            + "," + station(QStringLiteral("uuid-1"), QStringLiteral("Short"), stream)
            + "," + station(kUuid2, QStringLiteral("Good"), stream)
            + "]";
        const QVector<Track> tracks = RadioBrowserClient::parseStations(payload);
        QCOMPARE(tracks.size(), 1);
        QCOMPARE(tracks.at(0).title, QStringLiteral("Good"));
    }

    void dropsNonHttpFaviconAndCapsFields()
    {
        const QString stream = QStringLiteral("https://stream.example/live");
        const QByteArray payload = "["
            + station(kUuid1, QString(300, QLatin1Char('n')), stream,
                      QStringLiteral("javascript:alert(1)"))
            + "]";
        const QVector<Track> tracks = RadioBrowserClient::parseStations(payload);
        QCOMPARE(tracks.size(), 1);
        QCOMPARE(tracks.at(0).title.size(), 200);
        QVERIFY(tracks.at(0).artworkUrl.isEmpty());
    }

    void registerClickIgnoresBadUuid()
    {
        CountingNam nam;
        RadioBrowserClient client(&nam);
        client.registerClick(QStringLiteral("../../admin"));
        client.registerClick(QStringLiteral("abc/def"));
        client.registerClick(QString());
        QCOMPARE(nam.requested.size(), 0);

        client.registerClick(kUuid1);
        QCOMPARE(nam.requested.size(), 1);
        QVERIFY(nam.requested.at(0).endsWith(kUuid1));
        QVERIFY(!nam.requested.at(0).startsWith(QStringLiteral("https://api.radio-browser.info")));
    }

    void searchTriesEachMirrorThenFails()
    {
        CountingNam nam;
        RadioBrowserClient client(&nam);
        QSignalSpy failed(&client, &RadioBrowserClient::searchFailed);
        client.searchStations(QStringLiteral("lofi"));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);

        QStringList hosts;
        for (const QString &url : nam.requested)
            hosts.append(QUrl(url).host());
        QCOMPARE(hosts, (QStringList{QStringLiteral("all.api.radio-browser.info"),
                                     QStringLiteral("de1.api.radio-browser.info"),
                                     QStringLiteral("fi1.api.radio-browser.info"),
                                     QStringLiteral("de2.api.radio-browser.info")}));
    }
};

QTEST_GUILESS_MAIN(TestRadioBrowser)
#include "tst_radiobrowser.moc"
