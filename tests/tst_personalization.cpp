#include "LocalLibrary.h"
#include "PersonalMixes.h"
#include "RecommendationClient.h"
#include "TopMixes.h"
#include "ArtistCatalog.h"
#include "WrappedStats.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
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

TopTrack topOf(const Track &track, int plays, int listenedSec, qint64 lastPlayed)
{
    TopTrack entry;
    entry.track = track;
    entry.plays = plays;
    entry.listenedSec = listenedSec;
    entry.lastPlayed = lastPlayed;
    return entry;
}

bool containsKey(const QVector<Track> &tracks, const QString &key)
{
    for (const Track &track : tracks) {
        if (trackKey(track) == key)
            return true;
    }
    return false;
}

constexpr qint64 kNow = 1736500000; // 2025-01-10-ish

} // namespace

class TestPersonalization : public QObject
{
    Q_OBJECT

private slots:
    void tasteFeedbackRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        const Track track = makeTrack("Song", "Artist");
        const QString key = trackKey(track);
        QVERIFY(!library.hasTasteFeedback(TasteFeedbackKind::Hide, key));
        QVERIFY(library.setTasteFeedback(TasteFeedbackKind::Hide, key, true));
        QVERIFY(library.hasTasteFeedback(TasteFeedbackKind::Hide, key));
        QCOMPARE(library.tasteFeedbackKeys(TasteFeedbackKind::Hide), QStringList{key});
        QVERIFY(library.setTasteFeedback(TasteFeedbackKind::Hide, key, false));
        QVERIFY(!library.hasTasteFeedback(TasteFeedbackKind::Hide, key));

        QVERIFY(library.setTasteFeedback(TasteFeedbackKind::BanArtist,
                                         QStringLiteral("banned band"), true));
        QVERIFY(library.hasTasteFeedback(TasteFeedbackKind::BanArtist,
                                         QStringLiteral("banned band")));
    }

    void discoverWeeklySkipsHeardTracks()
    {
        PersonalizationInputs inputs;
        inputs.nowSecs = kNow;
        const Track heard = makeTrack("Heard", "Nova Lane");
        const Track fresh = makeTrack("Fresh", "Nova Lane");
        const Track freshElsewhere = makeTrack("New Reel", "Echo Harbor");
        inputs.history = {heard};
        inputs.topTracksAllTime = {topOf(heard, 9, 1800, kNow - 86400)};
        inputs.topArtists30d = {{QStringLiteral("Nova Lane"), 9, 1800}};
        inputs.catalogTracks = {fresh, heard, freshElsewhere};

        const GeneratedPlaylist mix = buildDiscoverWeekly(inputs, 10);
        QCOMPARE(mix.kind, QStringLiteral("discover-weekly"));
        QVERIFY(!containsKey(mix.tracks, trackKey(heard)));
        QVERIFY(containsKey(mix.tracks, trackKey(fresh)));
        // Same-artist (top artist) candidates rank first.
        QCOMPARE(mix.tracks.first().title, QStringLiteral("Fresh"));
    }

    void smartRuleWindows()
    {
        PersonalizationInputs inputs;
        inputs.nowSecs = kNow;
        const Track recent = makeTrack("Recent", "A");
        const Track old = makeTrack("Old Favorite", "B");
        const Track glimpse = makeTrack("Glimpse", "C");
        const Track likedOld = makeTrack("Liked Old", "D");
        inputs.topTracksAllTime = {
            topOf(recent, 12, 2400, kNow - 2 * 86400),
            topOf(old, 8, 1600, kNow - 30 * 86400),
            topOf(glimpse, 3, 10, kNow - 30 * 86400), // < 30s listened
            topOf(likedOld, 5, 900, kNow - 40 * 86400),
        };
        inputs.libraryTracks = {likedOld};
        inputs.prefs.likedTrackKeys.insert(trackKey(likedOld));

        // "Played 30s+ last week" — within 7 days, qualified.
        const SmartRule thisWeek{30, 0, 7, false};
        const QVector<Track> week = buildSmartPlaylist(thisWeek, inputs);
        QCOMPARE(week.size(), 1);
        QCOMPARE(week.first().title, QStringLiteral("Recent"));

        // "Not played in the last 14 days" — qualified old favorites.
        const SmartRule rediscover{30, 14, 0, false};
        const QVector<Track> found = buildSmartPlaylist(rediscover, inputs);
        QVERIFY(containsKey(found, trackKey(old)));
        QVERIFY(containsKey(found, trackKey(likedOld)));
        QVERIFY(!containsKey(found, trackKey(recent)));
        QVERIFY(!containsKey(found, trackKey(glimpse)));

        // Liked-only fill: library liked tracks join stats matches.
        const SmartRule likedRule{0, 30, 0, true};
        const QVector<Track> liked = buildSmartPlaylist(likedRule, inputs);
        QVERIFY(containsKey(liked, trackKey(likedOld)));
        QVERIFY(!containsKey(liked, trackKey(old)));

        // Params round-trip through JSON persistence.
        const SmartRule roundTripped = smartRuleFromParams(smartRuleToParams(rediscover));
        QCOMPARE(roundTripped.minListenedSec, 30);
        QCOMPARE(roundTripped.minAgeDays, 14);
        QCOMPARE(roundTripped.maxAgeDays, 0);
        QCOMPARE(roundTripped.likedOnly, false);
    }

    void daylistAndStaleness()
    {
        QCOMPARE(daylistName(8), QStringLiteral("Daylist: Morning Acoustic"));
        QCOMPARE(daylistName(13), QStringLiteral("Daylist: Daylight Drive"));
        QCOMPARE(daylistName(19), QStringLiteral("Daylist: Evening Unwind"));
        QCOMPARE(daylistName(2), QStringLiteral("Daylist: Night Frequencies"));

        PersonalizationInputs inputs;
        inputs.nowSecs = kNow;
        inputs.catalogTracks = {
            makeTrack("Highway Run", "A", QStringLiteral("upbeat pop")),
            makeTrack("Rainy Window", "B", QStringLiteral("acoustic folk")),
        };
        const GeneratedPlaylist day = buildDaylist(inputs, 13, 10);
        QCOMPARE(day.tracks.first().title, QStringLiteral("Highway Run"));

        QVERIFY(personalMixIsStale(QStringLiteral("discover-weekly"), kNow - 8 * 86400, kNow));
        QVERIFY(!personalMixIsStale(QStringLiteral("discover-weekly"), kNow - 86400, kNow));
        QVERIFY(personalMixIsStale(QStringLiteral("daylist"), kNow - 7 * 3600, kNow));
        QVERIFY(!personalMixIsStale(QStringLiteral("daylist"), kNow - 3600, kNow));
        // Daily mix goes stale at the calendar-day boundary.
        QVERIFY(personalMixIsStale(QStringLiteral("daily-mix"), kNow - 2 * 3600, kNow)
                == (QDateTime::fromSecsSinceEpoch(kNow - 2 * 3600).date()
                    != QDateTime::fromSecsSinceEpoch(kNow).date()));
    }

    void recommendationParsers()
    {
        const QJsonDocument deezerDoc = QJsonDocument::fromJson(QByteArrayLiteral(
            "{\"data\":[{\"id\":3135556,\"title\":\"One More Time\",\"duration\":320,"
            "\"artist\":{\"name\":\"Daft Punk\"},"
            "\"album\":{\"title\":\"Discovery\",\"cover_medium\":\"https://cdn.example.com/cover.jpg\"}},"
            "{\"id\":2,\"title\":\"\",\"artist\":{\"name\":\"X\"}}]}"));
        const QVector<Track> radio =
            RecommendationClient::parseDeezerRadioTracks(deezerDoc.object().value(QStringLiteral("data")).toArray());
        QCOMPARE(radio.size(), 1);
        QCOMPARE(radio.first().id, QStringLiteral("deezer_3135556"));
        QCOMPARE(radio.first().title, QStringLiteral("One More Time"));
        QCOMPARE(radio.first().artist, QStringLiteral("Daft Punk"));
        QCOMPARE(radio.first().album, QStringLiteral("Discovery"));
        QCOMPARE(radio.first().durationSec, 320);
        QCOMPARE(radio.first().artworkUrl, QStringLiteral("https://cdn.example.com/cover.jpg"));

        const QJsonDocument itunesDoc = QJsonDocument::fromJson(QByteArrayLiteral(
            "{\"results\":["
            "{\"wrapperType\":\"track\",\"kind\":\"song\",\"trackId\":123,\"trackName\":\"Levitating\","
            "\"artistName\":\"Dua Lipa\",\"collectionName\":\"Future Nostalgia\",\"trackTimeMillis\":203000,"
            "\"artworkUrl100\":\"https://cdn.example.com/100x100bb.jpg\",\"primaryGenreName\":\"Pop\"},"
            "{\"wrapperType\":\"collection\",\"trackName\":\"Not a song\"}]}"));
        const QVector<Track> songs =
            RecommendationClient::parseItunesSearchResults(itunesDoc.object().value(QStringLiteral("results")).toArray());
        QCOMPARE(songs.size(), 1);
        QCOMPARE(songs.first().id, QStringLiteral("itunes_123"));
        QCOMPARE(songs.first().artist, QStringLiteral("Dua Lipa"));
        QCOMPARE(songs.first().durationSec, 203);
        QCOMPARE(songs.first().genre, QStringLiteral("Pop"));
        QVERIFY(songs.first().artworkUrl.contains(QStringLiteral("600x600bb.jpg")));
    }

    void leadArtistOfACredit()
    {
        QCOMPARE(leadArtist(QStringLiteral("Dave,\u00a0Central Cee")), QStringLiteral("Dave"));
        QCOMPARE(leadArtist(QStringLiteral("Tyler, The Creator")), QStringLiteral("Tyler, The Creator"));
        QCOMPARE(leadArtist(QStringLiteral("Tyler, The Creator, Kali Uchis")), QStringLiteral("Tyler, The Creator"));
        QCOMPARE(leadArtist(QStringLiteral("Laufey")), QStringLiteral("Laufey"));
    }

    void topMixesFollowListening()
    {
        PersonalizationInputs inputs;
        QHash<QString, ArtistFacts> facts;
        const QStringList artists{QStringLiteral("Drake"), QStringLiteral("SZA"), QStringLiteral("Future"),
                                  QStringLiteral("Kehlani")};
        for (int a = 0; a < artists.size(); ++a) {
            const QString &artist = artists.at(a);
            for (int i = 0; i < 6; ++i)
                inputs.topTracks30d.append(
                    topOf(makeTrack(QStringLiteral("%1 %2").arg(artist).arg(i), artist), 10 - a, 900, kNow));
            ArtistFacts &fact = facts[artistKey(artist)];
            fact.genre = a % 2 ? QStringLiteral("R&B/Soul") : QStringLiteral("Hip-Hop/Rap");
            for (int i = 0; i < 6; ++i)
                fact.related.append(makeTrack(QStringLiteral("Near %1 %2").arg(artist).arg(i),
                                              QStringLiteral("Similar %1").arg(i)));
        }
        inputs.catalogTracks = {makeTrack(QStringLiteral("Demo"), QStringLiteral("Drake"))};
        inputs.prefs.hiddenTrackKeys.insert(QStringLiteral("Drake|Drake 0"));

        const QVector<TopMix> mixes = buildTopMixes(inputs, facts, 2);
        QStringList titles;
        for (const TopMix &mix : mixes)
            titles.append(mix.title);
        QCOMPARE(titles, (QStringList{QStringLiteral("Drake Mix"), QStringLiteral("SZA Mix"),
                                      QStringLiteral("Hip Hop Mix"), QStringLiteral("R&B Mix")}));
        // A genre mix shows an artist who is not on a cover yet.
        QCOMPARE(mixes.at(2).artist, QStringLiteral("Future"));

        const QVector<Track> drake = mixes.first().tracks;
        QCOMPARE(drake.first().artist, QStringLiteral("Drake"));
        QVERIFY(drake.at(1).artist != QStringLiteral("Drake"));
        QVERIFY(containsKey(drake, QStringLiteral("Similar 0|Near Drake 0")));
        QVERIFY(!containsKey(drake, QStringLiteral("Drake|Drake 0"))); // hidden by the listener
        for (const TopMix &mix : mixes)
            QVERIFY(!containsKey(mix.tracks, QStringLiteral("Drake|Demo")));
        QVERIFY(mixArtistsLine(drake, QStringLiteral("Drake")).endsWith(QStringLiteral(" and more")));
        QVERIFY(!mixArtistsLine(drake, QStringLiteral("Drake")).contains(QStringLiteral("Drake")));

        // Nothing known and nothing looked up: no mixes rather than thin ones.
        QVERIFY(buildTopMixes({}, {}).isEmpty());
    }

    void artistGenreComesFromTheExactArtist()
    {
        const QByteArray reply = R"({"results":[{"artistName":"Drake Bell","primaryGenreName":"Pop"},
            {"artistName":"drake","primaryGenreName":"Hip-Hop/Rap"}]})";
        QCOMPARE(ArtistCatalog::parseGenre(reply, QStringLiteral("Drake")), QStringLiteral("Hip-Hop/Rap"));
        QCOMPARE(ArtistCatalog::parseGenre(reply, QStringLiteral("SZA")), QString());
    }

    void wrappedAggregatesGenres()
    {
        const QVector<TopTrack> tracks = {
            topOf(makeTrack("One", "A", QStringLiteral("rock")), 5, 1000, kNow),
            topOf(makeTrack("Two", "B", QStringLiteral("rock")), 3, 600, kNow),
            topOf(makeTrack("Three", "C", QStringLiteral("jazz")), 4, 800, kNow),
            topOf(makeTrack("Four", "D"), 9, 900, kNow), // no genre
        };
        const QVector<TopArtist> artists = {{QStringLiteral("A"), 5, 1000}};
        const WrappedData wrapped = buildWrapped(2025, tracks, artists, 21, 6543);

        QCOMPARE(wrapped.year, 2025);
        QCOMPARE(wrapped.totalPlays, 21);
        QCOMPARE(wrapped.totalListenedSec, 6543);
        QCOMPARE(wrapped.topGenres.size(), 2);
        QCOMPARE(wrapped.topGenres.first().first, QStringLiteral("rock"));
        QCOMPARE(wrapped.topGenres.first().second, 8);
        QCOMPARE(wrapped.topGenres.at(1).first, QStringLiteral("jazz"));
    }
};

QTEST_GUILESS_MAIN(TestPersonalization)
#include "tst_personalization.moc"
