#include "AiClient.h"
#include "PersonalMixes.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QSettings>
#include <QtTest>

using namespace moodify;

namespace {

Track makeTrack(const QString &title, const QString &artist, const QString &genre = {})
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = QStringLiteral("yt-") + title;
    track.title = title;
    track.artist = artist;
    track.genre = genre;
    track.durationSec = 200;
    return track;
}

QByteArray groqPayload(const QString &content)
{
    const QJsonObject message{{QStringLiteral("content"), content}};
    const QJsonObject choice{{QStringLiteral("message"), message}};
    const QJsonObject root{{QStringLiteral("choices"), QJsonArray{choice}}};
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

} // namespace

class TestAiClient : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // QSettings needs an organization/application scope or writes
        // silently go nowhere (which masks the baked-key default-on
        // path in AiClient::reloadConfig under release builds).
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyAiClientTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_aiclient"));
        QSettings().remove(QStringLiteral("moodify/ai"));
        QSettings().sync();
    }

    void cloudResponseParsing()
    {
        const QString content = AiClient::contentFromResponse(
            groqPayload(QStringLiteral("{\"genres\":[\"Electronic\"]}")));
        QVERIFY(!content.isEmpty());

        QString error;
        const QByteArray errorPayload = QJsonDocument(QJsonObject{
            {QStringLiteral("error"),
             QJsonObject{{QStringLiteral("message"), QStringLiteral("rate limited")}}}})
                                            .toJson(QJsonDocument::Compact);
        QVERIFY(AiClient::contentFromResponse(errorPayload, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("rate limited"));

        QJsonObject object;
        QVERIFY(AiClient::jsonObjectFromContent(
            QStringLiteral("Sure!\n```json\n{\"a\":1}\n```"), &object));
        QCOMPARE(object.value(QStringLiteral("a")).toInt(), 1);
        QVERIFY(!AiClient::jsonObjectFromContent(QStringLiteral("no json here"), &object));

        QVERIFY(AiClient::endpointUrl().startsWith(QStringLiteral("https://api.groq.com/")));
        QVERIFY(!AiClient::endpointUrl().contains(QStringLiteral("127.0.0.1")));
        QVERIFY(!AiClient::endpointUrl().contains(QStringLiteral("localhost")));
    }

    void cloudDjLinesParseByIndexAndKey()
    {
        const QVector<Track> tracks = {makeTrack("One", "Alpha"), makeTrack("Two", "Beta")};
        const QString payload = QStringLiteral(
            "{\"lines\":[{\"index\":1,\"line\":\"Up next, Two by Beta.\"},"
            "{\"key\":\"Alpha|One\",\"line\":\"Good evening, One by Alpha.\"},"
            "{\"index\":9,\"line\":\"bogus\"},{\"index\":0,\"line\":\"\"}]}");
        const QHash<QString, QString> lines = AiClient::parseDjLines(payload, tracks);
        QCOMPARE(lines.value(QStringLiteral("Beta|Two")),
                 QStringLiteral("Up next, Two by Beta."));
        QCOMPARE(lines.value(QStringLiteral("Alpha|One")),
                 QStringLiteral("Good evening, One by Alpha."));
        QCOMPARE(lines.size(), 2);
    }

    void cloudRerankIsValidatedAndApplied()
    {
        const QVector<int> indices = AiClient::parseRerankIndices(
            QStringLiteral("{\"ids\":[2,0,2,-1,99,\"1\"]}"), 3);
        QCOMPARE(indices, QVector<int>({2, 0, 1}));

        const QVector<Track> tracks = {makeTrack("A", "X"), makeTrack("B", "Y"),
                                       makeTrack("C", "Z")};
        const QVector<Track> reranked = applyAiRerank(tracks, {2, 0, 99, 2});
        QCOMPARE(reranked.size(), 3);
        QCOMPARE(reranked.at(0).title, QStringLiteral("C"));
        QCOMPARE(reranked.at(1).title, QStringLiteral("A"));
        QCOMPARE(reranked.at(2).title, QStringLiteral("B"));
    }

    void speechRequestShapeAndDefaults()
    {
        QVERIFY(AiClient::speechEndpointUrl().startsWith(
            QStringLiteral("https://api.groq.com/openai/v1/audio/speech")));

        QSettings settings;
        settings.remove(QStringLiteral("moodify/ai/ttsModel"));
        settings.remove(QStringLiteral("moodify/ai/ttsVoice"));
        settings.sync(); // Windows QSettings: visible to other instances only after sync
        QCOMPARE(AiClient::ttsModel(), QStringLiteral("canopylabs/orpheus-v1-english"));
        QCOMPARE(AiClient::ttsVoice(), QStringLiteral("autumn"));

        const QJsonObject body = AiClient::buildSpeechRequestBody(
            QStringLiteral("Good evening, here's Rainy Window."),
            AiClient::ttsModel(), AiClient::ttsVoice());
        QCOMPARE(body.value(QStringLiteral("model")).toString(),
                 QStringLiteral("canopylabs/orpheus-v1-english"));
        QCOMPARE(body.value(QStringLiteral("voice")).toString(), QStringLiteral("autumn"));
        QCOMPARE(body.value(QStringLiteral("response_format")).toString(),
                 QStringLiteral("wav"));
        QVERIFY(body.value(QStringLiteral("input")).toString().contains(
            QStringLiteral("Rainy Window")));
    }

    void unconfiguredSpeechRequestIsNoOp()
    {
        QSettings settings;
        settings.setValue(QStringLiteral("moodify/ai/enabled"), false);
        settings.remove(QStringLiteral("moodify/ai/apiKey"));
        settings.sync(); // must be visible to AiClient's own QSettings read
        QNetworkAccessManager network;
        AiClient client(&network);
        QVERIFY(!client.isConfigured());
        QCOMPARE(client.requestSpeech(QStringLiteral("hello")), quint64(0));
        QCOMPARE(client.requestSpeech(QString()), quint64(0));
        QCOMPARE(client.requestDjLines({makeTrack("One", "Alpha")}, 20), quint64(0));
        QCOMPARE(client.requestDjSetDataset(QStringLiteral("Favorite artists: Alpha")),
                 quint64(0));
    }

    void djDatasetParsing()
    {
        const QVector<Track> tracks = AiClient::parseDjSetDataset(QStringLiteral(
            "{\"tracks\":[{\"title\":\"One\",\"artist\":\"Alpha\"},"
            "{\"title\":\"One\",\"artist\":\"alpha\"},"
            "{\"title\":\"\",\"artist\":\"Beta\"},"
            "{\"title\":\"Two\"},"
            "{\"title\":\"Three\",\"artist\":\"Gamma\"}]}"));
        QCOMPARE(tracks.size(), 2);
        QCOMPARE(tracks.at(0).title, QStringLiteral("One"));
        QCOMPARE(tracks.at(1).artist, QStringLiteral("Gamma"));

        QVERIFY(AiClient::parseDjSetDataset(QStringLiteral("not json")).isEmpty());
        QVERIFY(AiClient::parseDjSetDataset(QStringLiteral("{}")).isEmpty());

        QStringList items;
        for (int i = 0; i < 30; ++i)
            items.append(QStringLiteral("{\"title\":\"T%1\",\"artist\":\"A%1\"}").arg(i));
        const QVector<Track> capped = AiClient::parseDjSetDataset(
            QStringLiteral("{\"tracks\":[%1]}").arg(items.join(QLatin1Char(','))));
        QCOMPARE(capped.size(), 24);
    }

    void cloudRequestBodyShape()
    {
        const QJsonObject body = AiClient::buildRequestBody(
            QStringLiteral("openai/gpt-oss-120b"), QStringLiteral("sys"),
            QStringLiteral("user"), 512, 0.2);
        QCOMPARE(body.value(QStringLiteral("model")).toString(),
                 QStringLiteral("openai/gpt-oss-120b"));
        QCOMPARE(body.value(QStringLiteral("max_tokens")).toInt(), 512);
        QCOMPARE(body.value(QStringLiteral("messages")).toArray().size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestAiClient)
#include "tst_aiclient.moc"
