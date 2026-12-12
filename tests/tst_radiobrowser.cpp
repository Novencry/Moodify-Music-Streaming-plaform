#include "RadioBrowserClient.h"

#include <QtTest>

using namespace moodify;

class TestRadioBrowser : public QObject
{
    Q_OBJECT

private slots:
    void parsesStationsIntoPlayableTracks()
    {
        const QByteArray payload =
            "["
            "{\"stationuuid\":\"uuid-1\",\"name\":\"Jazz FM\","
            "\"url_resolved\":\"https://stream.example/jazz\","
            "\"url\":\"https://stream.example/jazz-alt\",\"country\":\"United Kingdom\","
            "\"tags\":\"jazz,smooth\",\"favicon\":\"https://img.example/jazz.png\",\"votes\":120},"
            "{\"stationuuid\":\"uuid-2\",\"name\":\"No Country FM\",\"url\":\"\",\"url_resolved\":\"\","
            "\"country\":\"\",\"tags\":\"rock\",\"favicon\":\"\"},"
            "{\"stationuuid\":\"\",\"name\":\"No UUID\",\"url_resolved\":\"https://stream.example/x\"},"
            "{\"stationuuid\":\"uuid-3\",\"name\":\"Fallback URL\",\"url_resolved\":\"\","
            "\"url\":\"http://stream.example:8000/live\",\"country\":\"\",\"tags\":\"\",\"favicon\":\"\"}"
            "]";

        const QVector<Track> tracks = RadioBrowserClient::parseStations(payload);
        // Stations without a uuid or any http stream URL are dropped.
        QCOMPARE(tracks.size(), 2);

        QCOMPARE(tracks.at(0).id, QStringLiteral("radiobrowser:uuid-1"));
        QCOMPARE(tracks.at(0).title, QStringLiteral("Jazz FM"));
        QCOMPARE(tracks.at(0).artist, QStringLiteral("United Kingdom"));
        QCOMPARE(tracks.at(0).genre, QStringLiteral("jazz"));
        QCOMPARE(tracks.at(0).localFile, QStringLiteral("https://stream.example/jazz"));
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
};

QTEST_GUILESS_MAIN(TestRadioBrowser)
#include "tst_radiobrowser.moc"
