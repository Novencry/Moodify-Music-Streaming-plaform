#include "DiscordBotClient.h"
#include "DiscordBotSetup.h"
#include "BotInstaller.h"
#include "DiscordRemote.h"

#include "SecureTokenStore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QSignalSpy>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <memory>
#include <utility>

using namespace moodify;

// Answers like bot/src/api.js for one play.
class FakeBot
{
public:
    QVector<std::pair<QString, QJsonObject>> requests;
    int trackCount = 0;

    bool listen()
    {
        QObject::connect(&m_server, &QTcpServer::newConnection, &m_server, [this] {
            while (QTcpSocket *socket = m_server.nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
                    buffer->append(socket->readAll());
                    handle(socket, *buffer);
                });
            }
        });
        return m_server.listen(QHostAddress::LocalHost);
    }
    int port() const { return m_server.serverPort(); }

private:
    void handle(QTcpSocket *socket, QByteArray &buffer)
    {
        const qsizetype split = buffer.indexOf("\r\n\r\n");
        if (split < 0)
            return;
        static const QRegularExpression length(QStringLiteral("content-length: *(\\d+)"),
                                               QRegularExpression::CaseInsensitiveOption);
        const QString head = QString::fromLatin1(buffer.left(split));
        const qsizetype size = length.match(head).captured(1).toLongLong();
        if (buffer.size() < split + 4 + size)
            return;
        const QString path = head.section(QLatin1Char(' '), 1, 1);
        const QJsonObject body = QJsonDocument::fromJson(buffer.mid(split + 4, size)).object();
        buffer.remove(0, split + 4 + size);
        requests.append({path, body});

        if (path == QLatin1String("/me/play")) {
            m_tracks = body.value(QStringLiteral("tracks")).toArray();
            trackCount = int(m_tracks.size());
            m_index = body.value(QStringLiteral("startIndex")).toInt();
        } else if (path == QLatin1String("/me/jump")) {
            m_index = body.value(QStringLiteral("trackIndex")).toInt();
        } else if (path == QLatin1String("/me/stop")) {
            m_tracks = {};
        }
        const QJsonObject reply{{QStringLiteral("active"), !m_tracks.isEmpty()},
                                {QStringLiteral("trackIndex"), m_index},
                                {QStringLiteral("track"), m_tracks.at(m_index).toObject()}};
        const QByteArray json = QJsonDocument(reply).toJson(QJsonDocument::Compact);
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                      + QByteArray::number(json.size()) + "\r\n\r\n" + json);
    }

    QTcpServer m_server;
    QJsonArray m_tracks;
    int m_index = 0;
};

class TestDiscordBotClient : public QObject
{
    Q_OBJECT

private slots:
    void addressValidation()
    {
        QVERIFY(DiscordBotClient::isValidAddress(QStringLiteral("http://127.0.0.1:7837")));
        QVERIFY(DiscordBotClient::isValidAddress(QStringLiteral("https://bot.example.com/moodify")));
        QVERIFY(!DiscordBotClient::isValidAddress(QString()));
        QVERIFY(!DiscordBotClient::isValidAddress(QStringLiteral("127.0.0.1:7837")));
        QVERIFY(!DiscordBotClient::isValidAddress(QStringLiteral("file:///C:/x")));
        QVERIFY(!DiscordBotClient::isValidAddress(QStringLiteral("http://user:pw@host")));
        QVERIFY(!DiscordBotClient::isValidAddress(QStringLiteral("http://host/?x=1")));
    }

    void requestCarriesTokenAndJson()
    {
        const QNetworkRequest request = DiscordBotClient::buildRequest(
            QUrl(QStringLiteral("http://127.0.0.1:7837/")), QStringLiteral("/play"), QStringLiteral("tok"));
        QCOMPARE(request.url().toString(), QStringLiteral("http://127.0.0.1:7837/play"));
        QCOMPARE(request.rawHeader("Authorization"), QByteArray("Bearer tok"));
        QCOMPARE(request.header(QNetworkRequest::ContentTypeHeader).toString(), QStringLiteral("application/json"));
        QVERIFY(!request.hasRawHeader("Origin"));
        QCOMPARE(request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
    }

    void slowRoutesWaitLongerThanTheBot()
    {
        const QUrl base(QStringLiteral("http://127.0.0.1:7837"));
        QCOMPARE(DiscordBotClient::buildRequest(base, QStringLiteral("/status"), QString()).transferTimeout(), 20000);
        QVERIFY(DiscordBotClient::buildRequest(base, QStringLiteral("/play"), QString()).transferTimeout() > 80000);
        QVERIFY(DiscordBotClient::buildRequest(base, QStringLiteral("/join"), QString()).transferTimeout() > 80000);
        QVERIFY(DiscordBotClient::buildRequest(base, QStringLiteral("/me/play"), QString()).transferTimeout() > 80000);
    }

    void requestKeepsBasePathAndQuery()
    {
        const QNetworkRequest request = DiscordBotClient::buildRequest(
            QUrl(QStringLiteral("https://h/moodify")), QStringLiteral("/state?guildId=123"), QString());
        QCOMPARE(request.url().toString(), QStringLiteral("https://h/moodify/state?guildId=123"));
        QVERIFY(!request.hasRawHeader("Authorization"));
    }

    void youtubeTrackSendsItsId()
    {
        Track track;
        track.source = TrackSource::YouTube;
        track.id = QStringLiteral("dQw4w9WgXcQ");
        track.title = QStringLiteral("Song");
        track.artist = QStringLiteral("Band");
        track.durationSec = 213;
        const QJsonObject payload = DiscordBotClient::trackPayload(track);
        QCOMPARE(payload.value(QStringLiteral("youtubeId")).toString(), track.id);
        QCOMPARE(payload.value(QStringLiteral("title")).toString(), track.title);
        QCOMPARE(payload.value(QStringLiteral("artist")).toString(), track.artist);
        QCOMPARE(payload.value(QStringLiteral("durationSec")).toInt(), 213);
    }

    void spotifyTrackUsesCachedMatchOrMetadata()
    {
        Track track;
        track.source = TrackSource::Spotify;
        track.id = QStringLiteral("4uLU6hMCjMI75M1A2tKUQC");
        track.title = QStringLiteral("Song");
        QVERIFY(!DiscordBotClient::trackPayload(track).contains(QStringLiteral("youtubeId")));
        QCOMPARE(DiscordBotClient::trackPayload(track, QStringLiteral("abcdefghijk"))
                     .value(QStringLiteral("youtubeId")).toString(),
                 QStringLiteral("abcdefghijk"));
        QVERIFY(!DiscordBotClient::trackPayload(track, QStringLiteral("not-an-id"))
                     .contains(QStringLiteral("youtubeId")));
    }

    void localFileIdIsNotSentAsYoutubeId()
    {
        Track track;
        track.id = QStringLiteral("local:C:/Music/a.mp3");
        track.title = QStringLiteral("A");
        const QJsonObject payload = DiscordBotClient::trackPayload(track);
        QVERIFY(!payload.contains(QStringLiteral("youtubeId")));
        QVERIFY(!payload.contains(QStringLiteral("durationSec")));
    }

    void reachabilityFromReplies()
    {
        using R = DiscordBotClient::Reachability;
        QCOMPARE(DiscordBotClient::reachabilityFor(200), R::Online);
        QCOMPARE(DiscordBotClient::reachabilityFor(0), R::Offline);
        QCOMPARE(DiscordBotClient::reachabilityFor(502), R::Offline);
        QCOMPARE(DiscordBotClient::reachabilityFor(401), R::Unpaired);
        QCOMPARE(DiscordBotClient::reachabilityFor(409), R::Online);
    }

    // Real socket to a closed localhost port: no bot, no Discord. Settings go
    // to this test executable's own QSettings scope.
    void unreachableBotReportsOffline()
    {
        QNetworkAccessManager network;
        DiscordBotClient client(&network);
        QVERIFY(client.setAddress(QStringLiteral("http://127.0.0.1:1")));
        QSignalSpy finished(&client, &DiscordBotClient::pairingFinished);
        client.pair(QStringLiteral("123456"));
        QVERIFY(finished.wait(20000));
        QCOMPARE(finished.at(0).at(0).toBool(), false);
        QVERIFY(finished.at(0).at(1).toString().contains(QStringLiteral("offline")));
        QCOMPARE(client.reachability(), DiscordBotClient::Reachability::Offline);
        QVERIFY(!client.isPaired());
    }

    void inviteUrlAsksOnlyForVoice()
    {
        const QString url = DiscordBotSetup::inviteUrl(QStringLiteral(" 123456789012345678 "));
        QCOMPARE(url, QStringLiteral("https://discord.com/oauth2/authorize?client_id=123456789012345678"
                                     "&scope=bot&permissions=3165184"));
        QCOMPARE(DiscordBotSetup::kInvitePermissions, qint64(1024 + 2048 + 16384 + 1048576 + 2097152));
        QVERIFY(DiscordBotSetup::inviteUrl(QStringLiteral("abc")).isEmpty());
        QVERIFY(DiscordBotSetup::inviteUrl(QStringLiteral("123&scope=admin")).isEmpty());
    }

    void envValuesReplaceInPlaceAndAppend()
    {
        const QString before = QStringLiteral("# comment\r\nDISCORD_BOT_TOKEN=\r\nBOT_PORT=7837\r\n");
        const QString after = DiscordBotSetup::withEnvValues(
            before, {{QStringLiteral("DISCORD_BOT_TOKEN"), QStringLiteral("abc\nEVIL=1")},
                     {QStringLiteral("ALLOWED_GUILD_IDS"), QStringLiteral("1,2")}});
        QCOMPARE(after, QStringLiteral("# comment\nDISCORD_BOT_TOKEN=abcEVIL=1\nBOT_PORT=7837\nALLOWED_GUILD_IDS=1,2\n"));
        QCOMPARE(DiscordBotSetup::envValue(after, QStringLiteral("BOT_PORT")), QStringLiteral("7837"));
        QVERIFY(DiscordBotSetup::envValue(after, QStringLiteral("EVIL")).isEmpty());
    }

    void botFolderSetupRoundTrip()
    {
        QTemporaryDir repo;
        QVERIFY(repo.isValid());
        QDir root(repo.path());
        QVERIFY(root.mkpath(QStringLiteral("bot/src")));
        QVERIFY(root.mkpath(QStringLiteral("build")));
        for (const QString &file : {QStringLiteral("bot/src/index.js"), QStringLiteral("bot/package.json")}) {
            QFile f(root.filePath(file));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        {
            QFile example(root.filePath(QStringLiteral("bot/.env.example")));
            QVERIFY(example.open(QIODevice::WriteOnly));
            example.write("DISCORD_BOT_TOKEN=\nALLOWED_GUILD_IDS=\n");
        }
        const QString botDir = DiscordBotSetup::findBotDir(root.filePath(QStringLiteral("build")));
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(botDir)), QDir::cleanPath(root.filePath(QStringLiteral("bot"))));
        QVERIFY(DiscordBotSetup::findBotDir(QDir::tempPath() + QStringLiteral("/no-such-place")).isEmpty());

        QString error;
        QVERIFY(DiscordBotSetup::writeEnv(botDir, {{QStringLiteral("ALLOWED_GUILD_IDS"),
                                                    QStringLiteral("123456789012345678,bad")}}, &error));
        QCOMPARE(DiscordBotSetup::allowedGuildIds(botDir), QStringList{QStringLiteral("123456789012345678")});

        QVERIFY(DiscordBotSetup::readPairingCode(botDir).isEmpty());
        QVERIFY(root.mkpath(QStringLiteral("bot/data")));
        QFile code(root.filePath(QStringLiteral("bot/data/pairing-code")));
        QVERIFY(code.open(QIODevice::WriteOnly));
        code.write("042137\n2026-12-12T10:00:00.000Z\n");
        code.close();
        QCOMPARE(DiscordBotSetup::readPairingCode(botDir), QStringLiteral("042137"));
        QVERIFY(!DiscordBotSetup::writeEnv(repo.path(), {}, &error));
    }

    void mePlayPayloadIsBounded()
    {
        QVector<Track> tracks(250);
        for (int i = 0; i < tracks.size(); ++i) {
            tracks[i].source = TrackSource::YouTube;
            tracks[i].title = QStringLiteral("Song %1").arg(i);
        }
        const QJsonObject payload = DiscordBotClient::mePlayPayload(tracks, 999);
        QCOMPARE(payload.value(QStringLiteral("tracks")).toArray().size(), 200); // the bot's limit
        QCOMPARE(payload.value(QStringLiteral("startIndex")).toInt(), 199);
        QCOMPARE(DiscordBotClient::mePlayPayload(tracks.mid(0, 3), -4).value(QStringLiteral("startIndex")).toInt(), 0);
        QVERIFY(!payload.contains(QStringLiteral("announceChannels")));
        QVERIFY(!payload.contains(QStringLiteral("announceColor")));
        QVERIFY(!payload.contains(QStringLiteral("shuffle")));
        QVERIFY(DiscordBotClient::mePlayPayload(tracks.mid(0, 2), 0, {}, {}, true)
                    .value(QStringLiteral("shuffle")).toBool());
        QCOMPARE(DiscordBotClient::mePlayPayload(tracks.mid(0, 1), 0, {}, QColor(QStringLiteral("#f4c2c2")))
                     .value(QStringLiteral("announceColor")).toInt(), 0xf4c2c2);
        const QJsonObject announce{{QStringLiteral("123456789012345678"), QStringLiteral("223456789012345678")}};
        QCOMPARE(DiscordBotClient::mePlayPayload(tracks.mid(0, 1), 0, announce)
                     .value(QStringLiteral("announceChannels")).toObject(), announce);
    }

    void meStateParses()
    {
        const QJsonObject reply{{QStringLiteral("active"), true},
                                {QStringLiteral("paused"), false},
                                {QStringLiteral("guildName"), QStringLiteral("Home")},
                                {QStringLiteral("channelName"), QStringLiteral("Lounge")},
                                {QStringLiteral("index"), 2},
                                {QStringLiteral("total"), 10},
                                {QStringLiteral("track"), QJsonObject{{QStringLiteral("title"), QStringLiteral("Song")},
                                                                      {QStringLiteral("artist"), QStringLiteral("Band")}}}};
        const DiscordBotClient::MeState state = DiscordBotClient::parseMeState(reply);
        QVERIFY(state.active);
        QVERIFY(!state.paused);
        QCOMPARE(state.channelName, QStringLiteral("Lounge"));
        QCOMPARE(state.guildName, QStringLiteral("Home"));
        QCOMPARE(state.index, 2);
        QCOMPARE(state.total, 10);
        QCOMPARE(state.trackTitle, QStringLiteral("Song"));
        QCOMPARE(state.trackArtist, QStringLiteral("Band"));
        QCOMPARE(state.trackIndex, 2); // older bots: list order, trackIndex == index
        QVERIFY(!state.shuffle);
        QCOMPARE(state.positionMs, 0);
        QVERIFY(!DiscordBotClient::parseMeState({}).active);

        QJsonObject shuffled = reply;
        shuffled.insert(QStringLiteral("trackIndex"), 7);
        shuffled.insert(QStringLiteral("shuffle"), true);
        shuffled.insert(QStringLiteral("positionMs"), 61500);
        shuffled.insert(QStringLiteral("durationMs"), 205000);
        const DiscordBotClient::MeState newer = DiscordBotClient::parseMeState(shuffled);
        QCOMPARE(newer.index, 2);
        QCOMPARE(newer.trackIndex, 7);
        QVERIFY(newer.shuffle);
        QCOMPARE(newer.positionMs, 61500);
        QCOMPARE(newer.durationMs, 205000);
        shuffled.insert(QStringLiteral("positionMs"), -5);
        QCOMPARE(DiscordBotClient::parseMeState(shuffled).positionMs, 0);
    }

    void remoteFindsAPickedSongInTheList()
    {
        QVector<Track> list(3);
        for (int i = 0; i < list.size(); ++i) {
            list[i].source = TrackSource::Spotify;
            list[i].id = QStringLiteral("id%1").arg(i);
            list[i].title = QStringLiteral("Song %1").arg(i);
            list[i].artist = QStringLiteral("Band");
        }
        Track picked = list.at(2);
        QCOMPARE(DiscordRemote::indexOf(list, picked), 2);
        picked.id = QStringLiteral("other-id"); // same song from another source
        picked.source = TrackSource::YouTube;
        picked.title = QStringLiteral("song 1");
        QCOMPARE(DiscordRemote::indexOf(list, picked), 1);
        picked.title = QStringLiteral("Not here");
        QCOMPARE(DiscordRemote::indexOf(list, picked), -1);
        QCOMPARE(DiscordRemote::indexOf({}, picked), -1);
    }

    void playWindowKeepsThePickedSong()
    {
        QCOMPARE(DiscordRemote::playWindow(3, 2, false), (QVector<int>{0, 1, 2}));
        // A long list starts at the pick and runs on in order.
        const QVector<int> middle = DiscordRemote::playWindow(500, 249, false);
        QCOMPARE(middle.size(), 200);
        QCOMPARE(middle.first(), 249);
        QCOMPARE(middle.last(), 448);
        const QVector<int> end = DiscordRemote::playWindow(500, 349, false);
        QCOMPARE(end.first(), 300);
        QCOMPARE(end.last(), 499);
        QCOMPARE(end.indexOf(349), 49);
        const QVector<int> shuffled = DiscordRemote::playWindow(500, 349, true);
        QCOMPARE(shuffled.size(), 200);
        QVERIFY(shuffled.contains(349));
        QVERIFY(std::is_sorted(shuffled.begin(), shuffled.end()));
        QCOMPARE(QSet<int>(shuffled.begin(), shuffled.end()).size(), 200);
    }

    // The remote against a stand-in bot over HTTP: what each click asks for.
    void clickedSongsPlayByTheirNumber()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyDiscordBotTest"));
        QSettings().clear();
        QSettings().setValue(QLatin1String(DiscordBotClient::kDeveloperModeKey), true);
        FakeBot bot;
        QVERIFY(bot.listen());
        const QString tokenKey = QStringLiteral("moodify/discordBot/pairingToken");
        SecureTokenStore::writeSecret(tokenKey, QStringLiteral("test"));
        QNetworkAccessManager network;
        DiscordBotClient client(&network);
        SecureTokenStore::removeSecret(tokenKey);
        QVERIFY(client.setAddress(QStringLiteral("http://127.0.0.1:%1").arg(bot.port())));
        DiscordRemote remote(&client);

        const auto numbered = [](const QString &name, int count) {
            QVector<Track> list(count);
            for (int i = 0; i < count; ++i) {
                list[i].title = QStringLiteral("%1 %2").arg(name).arg(i + 1);
                list[i].artist = QStringLiteral("Band");
            }
            return list;
        };
        const auto startTitle = [&bot] {
            const QJsonObject body = bot.requests.last().second;
            return body.value(QStringLiteral("tracks")).toArray()
                .at(body.value(QStringLiteral("startIndex")).toInt()).toObject()
                .value(QStringLiteral("title")).toString();
        };
        const auto paths = [&bot] {
            QStringList list;
            for (const auto &request : bot.requests) {
                if (request.first.startsWith(QLatin1String("/me/")) && request.first != QLatin1String("/me/state"))
                    list.append(request.first);
            }
            return list;
        };

        // Two clicks while the bot is still being reached: the last one plays.
        const QVector<Track> longList = numbered(QStringLiteral("Long"), 500);
        remote.playFrom(longList.at(4), longList, false, 4);
        remote.playFrom(longList.at(349), longList, false, 349);
        QTRY_VERIFY(remote.isActive());
        QCOMPARE(paths(), QStringList{QStringLiteral("/me/play")});
        QCOMPARE(remote.currentTrack().title, QStringLiteral("Long 350"));

        // Same list, song already sent: a jump. Not sent: the list again.
        bot.requests.clear();
        remote.playFrom(longList.at(399), longList, false, 399);
        QTRY_COMPARE(remote.currentTrack().title, QStringLiteral("Long 400"));
        QCOMPARE(paths(), QStringList{QStringLiteral("/me/jump")});
        bot.requests.clear();
        remote.playFrom(longList.at(2), longList, false, 2);
        QTRY_COMPARE(remote.currentTrack().title, QStringLiteral("Long 3"));
        QCOMPARE(paths(), QStringList{QStringLiteral("/me/play")});

        // A song that is also in the playing list, picked in another
        // playlist: that playlist's order counts.
        QVector<Track> other = numbered(QStringLiteral("Other"), 3);
        other[1] = longList.at(2);
        bot.requests.clear();
        remote.playFrom(other.at(1), other, false, 1);
        QTRY_COMPARE(bot.trackCount, 3);
        QCOMPARE(paths(), QStringList{QStringLiteral("/me/play")});
        QCOMPARE(startTitle(), QStringLiteral("Long 3"));
        QTRY_COMPARE(remote.state().trackIndex, 1);

        // The second copy of a repeated song.
        QVector<Track> repeated = numbered(QStringLiteral("Twice"), 4);
        repeated[3] = repeated.at(0);
        remote.playFrom(repeated.at(3), repeated, false, 3);
        QTRY_COMPARE(bot.trackCount, 4);
        QTRY_COMPARE(remote.state().trackIndex, 3);

        // Developer mode turned off: the play ends, and nothing starts one.
        const auto setDeveloperMode = [](bool on) {
            QSettings().setValue(QLatin1String(DiscordBotClient::kDeveloperModeKey), on);
        };
        setDeveloperMode(false);
        remote.shutDown();
        QTRY_VERIFY(!remote.isActive());
        bot.requests.clear();
        remote.playFrom(other.at(1), other, false, 1);
        QTest::qWait(50);
        QCOMPARE(paths(), QStringList());

        // Turned off while the bot is joining: it is told to stop.
        setDeveloperMode(true);
        remote.playFrom(other.at(1), other, false, 1);
        QTRY_VERIFY(paths().contains(QStringLiteral("/me/play")));
        setDeveloperMode(false);
        remote.shutDown();
        QTRY_VERIFY(paths().contains(QStringLiteral("/me/stop")));
        QTRY_VERIFY(!remote.isActive());
    }

    void remoteMirrorsTheBotForViews()
    {
        QNetworkAccessManager network;
        DiscordBotClient client(&network);
        DiscordRemote remote(&client);
        QSignalSpy active(&remote, &DiscordRemote::activeChanged);
        QSignalSpy track(&remote, &DiscordRemote::trackChanged);
        QSignalSpy playback(&remote, &DiscordRemote::playbackStateChanged);
        QSignalSpy position(&remote, &DiscordRemote::positionMillisecondsChanged);

        DiscordBotClient::MeState state;
        state.active = true;
        state.trackTitle = QStringLiteral("Song");
        state.trackArtist = QStringLiteral("Band");
        state.trackIndex = 4; // not in a list this Moodify sent: title and artist only
        state.positionMs = 30000;
        state.durationMs = 200000; // the track itself has no length here
        emit client.meStateChanged(state);
        QCOMPARE(active.size(), 1);
        QVERIFY(active.at(0).at(0).toBool());
        QCOMPARE(track.size(), 1);
        QCOMPARE(track.at(0).at(0).value<Track>().title, QStringLiteral("Song"));
        QCOMPARE(playback.size(), 1);
        QVERIFY(playback.at(0).at(0).toBool());
        QCOMPARE(position.at(0).at(0).toInt(), 30000);
        QCOMPARE(position.at(0).at(1).toInt(), 200000);
        QCOMPARE(remote.durationMilliseconds(), 200000);
        QVERIFY(remote.positionMilliseconds() >= 30000);

        emit client.meStateChanged(state); // same song: only the position moves
        QCOMPARE(track.size(), 1);
        QCOMPARE(playback.size(), 1);
        QCOMPARE(position.size(), 2);

        state.paused = true;
        emit client.meStateChanged(state);
        QCOMPARE(playback.size(), 2);
        QVERIFY(!playback.at(1).at(0).toBool());
        QCOMPARE(remote.positionMilliseconds(), 30000); // paused: no estimate

        state.paused = false;
        state.trackTitle = QStringLiteral("Next");
        emit client.meStateChanged(state);
        QCOMPARE(track.size(), 2);
        QCOMPARE(track.at(1).at(0).value<Track>().title, QStringLiteral("Next"));

        emit client.meStateChanged(DiscordBotClient::MeState{});
        QCOMPARE(active.size(), 2);
        QVERIFY(!active.at(1).at(0).toBool());
        QVERIFY(remote.currentTrack().title.isEmpty());
        QCOMPARE(track.size(), 2); // views go back to the local player via activeChanged
    }

    void applicationIdComesFromTheToken()
    {
        // First segment: base64 of the bot's id (here 123456789012345678).
        QCOMPARE(DiscordBotSetup::applicationIdFromToken(
                     QStringLiteral("MTIzNDU2Nzg5MDEyMzQ1Njc4") + QStringLiteral(".GhXyZa.abcdefghijklmnopqrstuvwxyz0123456789AB")),
                 QStringLiteral("123456789012345678"));
        QVERIFY(DiscordBotSetup::applicationIdFromToken(QStringLiteral("not-a-token")).isEmpty());
        QVERIFY(DiscordBotSetup::applicationIdFromToken(QString()).isEmpty());
    }

    void tokenMovesOutOfEnvIntoProtectedFile()
    {
        QTemporaryDir bot;
        QVERIFY(bot.isValid());
        QVERIFY(QDir(bot.path()).mkpath(QStringLiteral("src")));
        for (const QString &file : {QStringLiteral("src/index.js"), QStringLiteral("package.json")}) {
            QFile f(bot.filePath(file));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QFile env(bot.filePath(QStringLiteral(".env")));
        QVERIFY(env.open(QIODevice::WriteOnly));
        env.write("DISCORD_BOT_TOKEN=secret-token\nALLOWED_GUILD_IDS=123456789012345678\n");
        env.close();

        QString error;
        QVERIFY(DiscordBotSetup::moveEnvTokenToStore(bot.path(), &error));
        QCOMPARE(DiscordBotSetup::storedBotToken(bot.path()), QStringLiteral("secret-token"));
        QVERIFY(env.open(QIODevice::ReadOnly));
        const QByteArray envText = env.readAll();
        env.close();
        QVERIFY(!envText.contains("DISCORD_BOT_TOKEN"));
        QVERIFY(envText.contains("ALLOWED_GUILD_IDS=123456789012345678"));
        QFile stored(bot.filePath(QStringLiteral("data/bot-token.protected")));
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QVERIFY2(!stored.readAll().contains("secret-token"), "the token must not be stored in clear");

        QCOMPARE(DiscordBotSetup::botProcessEnvironment(bot.path()).value(QStringLiteral("DISCORD_BOT_TOKEN")),
                 QStringLiteral("secret-token"));
        QVERIFY(!DiscordBotSetup::moveEnvTokenToStore(bot.path(), &error)); // nothing left to move
    }

    void embeddedBotUnpacksUpdatesAndRemoves()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QString error;
        bool lockChanged = false;
        QVERIFY2(BotInstaller::unpackBundle(root.path(), &error, &lockChanged), qPrintable(error));
        QVERIFY(lockChanged); // first install
        const QString bot = BotInstaller::botDir(root.path());
        QVERIFY(DiscordBotSetup::isBotDir(bot));
        QVERIFY(QFileInfo::exists(bot + QStringLiteral("/package-lock.json")));
        QVERIFY(QFileInfo::exists(root.filePath(QStringLiteral("scripts/bot.ps1"))));
        QCOMPARE(DiscordBotSetup::startScriptPath(bot).replace(QLatin1Char('\\'), QLatin1Char('/')),
                 QDir::cleanPath(root.filePath(QStringLiteral("scripts/bot.ps1"))));
        // Only what the bot needs to run.
        QVERIFY(!QFileInfo::exists(bot + QStringLiteral("/.env.example")));
        QVERIFY(!QFileInfo::exists(bot + QStringLiteral("/test")));
        QVERIFY(!QFileInfo::exists(bot + QStringLiteral("/Dockerfile")));
        QCOMPARE(BotInstaller::installedVersion(bot), BotInstaller::embeddedVersion());
        QVERIFY(BotInstaller::isInstalled(root.path()));
        QVERIFY(!BotInstaller::updateAvailable(root.path()));

        // Update keeps the user's settings and data, and drops stale sources.
        QFile env(bot + QStringLiteral("/.env"));
        QVERIFY(env.open(QIODevice::WriteOnly));
        env.write("OWNER_USER_ID=123456789012345678\n");
        env.close();
        QVERIFY(QDir(bot).mkpath(QStringLiteral("data")));
        QFile token(bot + QStringLiteral("/data/bot-token.protected"));
        QVERIFY(token.open(QIODevice::WriteOnly));
        token.write("x");
        token.close();
        QFile stale(bot + QStringLiteral("/src/removed-in-new-version.js"));
        QVERIFY(stale.open(QIODevice::WriteOnly));
        stale.close();

        QVERIFY2(BotInstaller::unpackBundle(root.path(), &error, &lockChanged), qPrintable(error));
        QVERIFY(!lockChanged);
        QVERIFY(QFileInfo::exists(bot + QStringLiteral("/.env")));
        QVERIFY(QFileInfo::exists(bot + QStringLiteral("/data/bot-token.protected")));
        QVERIFY(!QFileInfo::exists(stale.fileName()));

        QVERIFY2(BotInstaller::removeInstall(root.path(), &error), qPrintable(error));
        QVERIFY(!QFileInfo::exists(bot));
        QVERIFY(!QFileInfo::exists(root.filePath(QStringLiteral("scripts"))));
        QVERIFY(!BotInstaller::isInstalled(root.path()));
    }

    void nodeDownloadIsCheckedAgainstItsHash()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(QStringLiteral("node.zip")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("abc");
        file.close();
        // SHA-256 of "abc".
        QVERIFY(BotInstaller::sha256Matches(file.fileName(),
                                            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QVERIFY(!BotInstaller::sha256Matches(file.fileName(),
                                             "97cde0e6f2bfc44422cdb37ea507ca06f257b8bd70852ee532d44684e46561fc"));
        const BotInstaller::NodeRelease release = BotInstaller::nodeRelease();
        QVERIFY(release.url.startsWith(QStringLiteral("https://nodejs.org/dist/")));
        QCOMPARE(release.sha256.size(), 64);
        QVERIFY(release.url.endsWith(release.folder + QStringLiteral(".zip")));
    }

    void guildsParse()
    {
        const QJsonObject reply{{QStringLiteral("guilds"),
                                 QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("1")},
                                                        {QStringLiteral("name"), QStringLiteral("Home")},
                                                        {QStringLiteral("voiceChannels"),
                                                         QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("2")},
                                                                                {QStringLiteral("name"), QStringLiteral("General")}},
                                                                    QJsonObject{{QStringLiteral("name"), QStringLiteral("no id")}}}}},
                                            QJsonObject{{QStringLiteral("name"), QStringLiteral("no id")}}}}};
        const auto guilds = DiscordBotClient::parseGuilds(reply);
        QCOMPARE(guilds.size(), 1);
        QCOMPARE(guilds.at(0).name, QStringLiteral("Home"));
        QCOMPARE(guilds.at(0).voiceChannels.size(), 1);
        QCOMPARE(guilds.at(0).voiceChannels.at(0).name, QStringLiteral("General"));
        QVERIFY(guilds.at(0).allowed);
        QVERIFY(guilds.at(0).textChannels.isEmpty());
        const auto withText = DiscordBotClient::parseGuilds(QJsonObject{
            {QStringLiteral("guilds"),
             QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("1")},
                                    {QStringLiteral("textChannels"),
                                     QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("3")},
                                                            {QStringLiteral("name"), QStringLiteral("music")}}}}}}}});
        QCOMPARE(withText.at(0).textChannels.size(), 1);
        QCOMPARE(withText.at(0).textChannels.at(0).name, QStringLiteral("music"));
        const auto setup = DiscordBotClient::parseGuilds(QJsonObject{
            {QStringLiteral("guilds"), QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("9")},
                                                              {QStringLiteral("allowed"), false}}}}});
        QCOMPARE(setup.size(), 1);
        QVERIFY(!setup.at(0).allowed);
    }
};

QTEST_GUILESS_MAIN(TestDiscordBotClient)
#include "tst_discordbotclient.moc"
