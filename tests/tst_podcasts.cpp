#include "LocalLibrary.h"
#include "PodcastRss.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace moodify;

namespace {

const char *kFeedXml = ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<rss version=\"2.0\" xmlns:itunes=\"http://www.itunes.com/dtds/podcast-1.0.dtd\">\n"
    "  <channel>\n"
    "    <title>Midnight Frequency</title>\n"
    "    <itunes:image href=\"https://example.com/show.jpg\"/>\n"
    "    <item>\n"
    "      <title><![CDATA[Episode One: Beginnings]]></title>\n"
    "      <guid isPermaLink=\"false\">ep-001</guid>\n"
    "      <pubDate>Mon, 06 Jan 2025 10:00:00 GMT</pubDate>\n"
    "      <itunes:duration>1:02:03</itunes:duration>\n"
    "      <enclosure url=\"https://example.com/ep1.mp3\" type=\"audio/mpeg\" length=\"12345\"/>\n"
    "    </item>\n"
    "    <item>\n"
    "      <title>Episode Two</title>\n"
    "      <pubDate>Tue, 13 Jan 2025 10:00:00 GMT</pubDate>\n"
    "      <enclosure url=\"https://example.com/ep2.m4a\" type=\"audio/x-m4a\"/>\n"
    "      <enclosure url=\"https://example.com/ep2.mp3\" type=\"audio/mpeg\"/>\n"
    "    </item>\n"
    "    <item>\n"
    "      <title>No audio here</title>\n"
    "      <guid>ep-skip</guid>\n"
    "    </item>\n"
    "  </channel>\n"
    "</rss>\n");

} // namespace

class TestPodcasts : public QObject
{
    Q_OBJECT

private slots:
    void parsesRssFeed()
    {
        PodcastFeed feed;
        QString error;
        QVERIFY2(parsePodcastRss(QByteArray(kFeedXml), &feed, &error), qPrintable(error));
        QCOMPARE(feed.title, QStringLiteral("Midnight Frequency"));
        QCOMPARE(feed.artworkUrl, QStringLiteral("https://example.com/show.jpg"));
        // The enclosure-less item is skipped.
        QCOMPARE(feed.episodes.size(), 2);

        const PodcastRssEpisode &first = feed.episodes.at(0);
        QCOMPARE(first.guid, QStringLiteral("ep-001"));
        QCOMPARE(first.title, QStringLiteral("Episode One: Beginnings"));
        QCOMPARE(first.audioUrl, QStringLiteral("https://example.com/ep1.mp3"));
        QCOMPARE(first.durationSec, 3723);
        QVERIFY(first.publishedAt > 0);

        // Second item: guid falls back to the (audio) enclosure URL.
        const PodcastRssEpisode &second = feed.episodes.at(1);
        QCOMPARE(second.guid, QStringLiteral("https://example.com/ep2.mp3"));
        QCOMPARE(second.durationSec, 0);
    }

    void malformedXmlFails()
    {
        PodcastFeed feed;
        QString error;
        QVERIFY(!parsePodcastRss(QByteArrayLiteral("<rss><channel><item>"), &feed, &error));
        QVERIFY(!error.isEmpty());
    }

    void subscriptionAndResumeRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        const QString feedUrl = QStringLiteral("https://example.com/feed.xml");
        QVERIFY(library.addPodcastSubscription(
            feedUrl, QStringLiteral("Midnight Frequency"), QStringLiteral("https://example.com/show.jpg")));
        QCOMPARE(library.podcastSubscriptions().size(), 1);
        QVERIFY(library.setPodcastAutoDownload(feedUrl, true));
        QVERIFY(library.podcastSubscriptions().first().autoDownload);

        PodcastEpisode episode;
        episode.feedUrl = feedUrl;
        episode.guid = QStringLiteral("ep-001");
        episode.title = QStringLiteral("Episode One");
        episode.audioUrl = QStringLiteral("https://example.com/ep1.mp3");
        episode.durationSec = 3723;
        QCOMPARE(library.upsertPodcastEpisodes(feedUrl, {episode}), 1);
        QVERIFY(library.setEpisodeResume(feedUrl, QStringLiteral("ep-001"), 123456, false));
        QVERIFY(library.setEpisodeLocalFile(feedUrl, QStringLiteral("ep-001"),
                                            QStringLiteral("/podcasts/ep1.mp3")));

        // A refresh upsert (new title) preserves resume + downloaded file.
        PodcastEpisode refreshed = episode;
        refreshed.title = QStringLiteral("Episode One (Remastered)");
        QCOMPARE(library.upsertPodcastEpisodes(feedUrl, {refreshed}), 1);

        const QVector<PodcastEpisode> episodes = library.podcastEpisodes(feedUrl);
        QCOMPARE(episodes.size(), 1);
        QCOMPARE(episodes.first().title, QStringLiteral("Episode One (Remastered)"));
        QCOMPARE(episodes.first().resumeMs, 123456);
        QCOMPARE(episodes.first().localFile, QStringLiteral("/podcasts/ep1.mp3"));
        QVERIFY(!episodes.first().finished);

        QVERIFY(library.setEpisodeResume(feedUrl, QStringLiteral("ep-001"), 3700000, true));
        QVERIFY(library.podcastEpisodes(feedUrl).first().finished);

        QVERIFY(library.removePodcastSubscription(feedUrl));
        QVERIFY(library.podcastSubscriptions().isEmpty());
        QVERIFY(library.podcastEpisodes(feedUrl).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPodcasts)
#include "tst_podcasts.moc"
