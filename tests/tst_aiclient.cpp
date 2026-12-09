#include "AiClient.h"
#include "PromptPlaylist.h"

#include <QJsonArray>
#include <QJsonDocument>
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

PersonalizationInputs fixtureInputs()
{
    PersonalizationInputs inputs;
    inputs.nowSecs = 1736500000;
    inputs.catalogTracks = {
        makeTrack("Rainy Window", "Nova Lane", QStringLiteral("soul ballad")),
        makeTrack("Highway Run", "Echo Harbor", QStringLiteral("upbeat rock")),
        makeTrack("Beast Mode", "Iron Wake", QStringLiteral("metal electronic")),
        makeTrack("Quiet Focus", "Paper Planes", QStringLiteral("ambient lofi")),
    };
    inputs.libraryTracks = inputs.catalogTracks;
    return inputs;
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

    void cloudPromptPlanMergesIntoLocalBuilder()
    {
        const PromptPlan plan = AiClient::parsePromptPlan(QStringLiteral(
            "{\"genres\":[\"Electronic\",\"electronic\",\" Jazz \"],"
            "\"artists\":[\"Iron Wake\"]}"));
        QCOMPARE(plan.genreKeywords.size(), 2);
        QCOMPARE(plan.artists.size(), 1);

        const PersonalizationInputs inputs = fixtureInputs();
        const QVector<Track> planned =
            buildPromptPlaylist(QStringLiteral("zzz qqq"), inputs, plan, 10);
        QVERIFY(!planned.isEmpty());
        QCOMPARE(planned.first().title, QStringLiteral("Beast Mode"));

        QVERIFY(AiClient::parsePromptPlan(QStringLiteral("not json")).isEmpty());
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
