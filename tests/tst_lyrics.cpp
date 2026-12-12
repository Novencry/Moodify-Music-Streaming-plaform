// LyricsClient precise matching: normalized title/artist identity
// plus duration must gate candidate acceptance — a synced wrong song
// (same title, different artist; cover/live variants) must not win.
#include <QtTest>

#include "LyricsClient.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>

#include <cstring>

using namespace moodify;

namespace {

// Canned reply for the parallel-race tests: finishes after a fixed
// delay so provider arrival order is deterministic.
class FakeReply : public QNetworkReply
{
public:
    FakeReply(const QUrl &url, const QByteArray &body, bool fail, int delayMs, QObject *parent)
        : QNetworkReply(parent), m_body(body)
    {
        setUrl(url);
        setOperation(QNetworkAccessManager::GetOperation);
        setOpenMode(QIODevice::ReadOnly);
        setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, fail ? 404 : 200);
        if (fail)
            setError(QNetworkReply::ContentNotFoundError, QStringLiteral("not found"));
        QTimer::singleShot(delayMs, this, [this] {
            if (m_done)
                return;
            m_done = true;
            emit readyRead();
            emit finished();
        });
    }

    void abort() override
    {
        if (m_done)
            return;
        m_done = true;
        setError(QNetworkReply::OperationCanceledError, QStringLiteral("aborted"));
        emit finished();
    }

protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        if (m_pos >= m_body.size())
            return -1;
        const qint64 n = qMin<qint64>(maxSize, m_body.size() - m_pos);
        std::memcpy(data, m_body.constData() + m_pos, size_t(n));
        m_pos += n;
        return n;
    }
    qint64 bytesAvailable() const override
    {
        return m_body.size() - m_pos + QNetworkReply::bytesAvailable();
    }

private:
    QByteArray m_body;
    qint64 m_pos = 0;
    bool m_done = false;
};

class FakeNam : public QNetworkAccessManager
{
public:
    QByteArray lrclibBody;
    QByteArray simpBody;
    int lrclibDelayMs = 0;
    int simpDelayMs = 0;

protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request,
                                 QIODevice *) override
    {
        const QString host = request.url().host();
        if (host == QStringLiteral("lrclib.net"))
            return new FakeReply(request.url(), lrclibBody, false, lrclibDelayMs, this);
        if (host == QStringLiteral("api-lyrics.simpmusic.org"))
            return new FakeReply(request.url(), simpBody, false, simpDelayMs, this);
        return new FakeReply(request.url(), {}, true, 0, this);
    }
};

void enableOnlyProviders(std::initializer_list<const char *> keep)
{
    for (const QString &provider : LyricsClient::allProviders()) {
        bool on = false;
        for (const char *name : keep)
            on = on || provider == QLatin1String(name);
        LyricsClient::setProviderEnabled(provider, on);
    }
}

void enableAllProviders()
{
    for (const QString &provider : LyricsClient::allProviders())
        LyricsClient::setProviderEnabled(provider, true);
}

} // namespace

class TestLyricsMatch : public QObject
{
    Q_OBJECT

private slots:
    void exactMatchScoresHigh()
    {
        QVERIFY(LyricsClient::isPlausibleMatch(QStringLiteral("Adele"),
                                               QStringLiteral("Hello"),
                                               QStringLiteral("Adele"),
                                               QStringLiteral("Hello"), 295, 295, true));
        QVERIFY(LyricsClient::matchScore(QStringLiteral("Adele"), QStringLiteral("Hello"),
                                         QStringLiteral("Adele"), QStringLiteral("Hello"),
                                         295, 295, true)
                > 80);
    }

    void sameTitleDifferentArtistRejected()
    {
        // "Hello" by someone else, synced and same duration: the
        // artist contradiction must sink it.
        QVERIFY(!LyricsClient::isPlausibleMatch(QStringLiteral("Adele"),
                                                QStringLiteral("Hello"),
                                                QStringLiteral("Lionel Richie"),
                                                QStringLiteral("Hello"), 295, 295, true));
    }

    void syncedBonusCannotOutweighCorrectSong()
    {
        const int wrong = LyricsClient::matchScore(QStringLiteral("Adele"),
                                                   QStringLiteral("Hello"),
                                                   QStringLiteral("Lionel Richie"),
                                                   QStringLiteral("Hello"), 295, 295, true);
        const int correct = LyricsClient::matchScore(QStringLiteral("Adele"),
                                                     QStringLiteral("Hello"),
                                                     QStringLiteral("Adele"),
                                                     QStringLiteral("Hello"), 295, 295, false);
        QVERIFY(correct > wrong);
    }

    void wrongTitleRejected()
    {
        QVERIFY(!LyricsClient::isPlausibleMatch(QStringLiteral("Adele"),
                                                QStringLiteral("Hello"),
                                                QStringLiteral("Adele"),
                                                QStringLiteral("Goodbye"), 295, 295, true));
    }

    void noiseSuffixesStillMatch()
    {
        // Candidate titles carrying YouTube-style suffixes clean down
        // to the plain title.
        QVERIFY(LyricsClient::isPlausibleMatch(
            QStringLiteral("Adele"), QStringLiteral("Hello"), QStringLiteral("Adele"),
            QStringLiteral("Hello (Official Music Video)"), 295, 300, false));
    }

    void diacriticsAndCaseMatch()
    {
        QVERIFY(LyricsClient::isPlausibleMatch(QStringLiteral("Beyonce"),
                                               QStringLiteral("Halo"),
                                               QStringLiteral("Beyoncé"),
                                               QStringLiteral("HALO"), 261, 262, false));
    }

    void featuringStripped()
    {
        QVERIFY(LyricsClient::isPlausibleMatch(
            QStringLiteral("Artist"), QStringLiteral("Song (feat. Guest)"),
            QStringLiteral("Artist feat. Guest"), QStringLiteral("Song"), 200, 201, false));
    }

    void unknownCandidateArtistMatchesOnTitle()
    {
        QVERIFY(LyricsClient::isPlausibleMatch(QStringLiteral("Adele"),
                                               QStringLiteral("Hello"), QString(),
                                               QStringLiteral("Hello"), 295, 295, true));
    }

    void liveDurationDriftStillMatches()
    {
        // Exact title+artist with a 90s-longer live cut: duration
        // penalizes but must not reject the (same-words) lyrics.
        QVERIFY(LyricsClient::isPlausibleMatch(QStringLiteral("Adele"),
                                               QStringLiteral("Hello"),
                                               QStringLiteral("Adele"),
                                               QStringLiteral("Hello"), 295, 385, true));
    }

    void emptyTitleNeverMatches()
    {
        QVERIFY(!LyricsClient::isPlausibleMatch(QStringLiteral("Adele"),
                                                QStringLiteral("Hello"),
                                                QStringLiteral("Adele"), QString(), 295, 295,
                                                true));
    }

    // Parallel race: a synced hit from a later provider beats an
    // earlier plain hit, and exactly one lyricsReady is emitted.
    void parallelSyncedBeatsPlain()
    {
        enableOnlyProviders({"lrclib", "simpmusic"});
        FakeNam nam;
        // LRCLIB answers plain, but slowly; SimpMusic answers synced fast.
        nam.lrclibBody = R"({"plainLyrics":"plain words"})";
        nam.lrclibDelayMs = 80;
        nam.simpBody = R"({"data":[{"syncedLyrics":"[00:01.00]synced words"}]})";
        nam.simpDelayMs = 5;

        LyricsClient client(&nam);
        QSignalSpy ready(&client, &LyricsClient::lyricsReady);
        QSignalSpy failed(&client, &LyricsClient::lyricsFailed);
        // Unique title: never collides with a real disk-cache entry.
        client.fetch(QStringLiteral("ParallelRaceArtist1"),
                     QStringLiteral("ParallelRaceSong1"), QString(), 200, QString());
        QVERIFY(ready.wait(3000));
        QCOMPARE(ready.count(), 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(ready.at(0).at(3).value<LyricsClient::Format>(), LyricsClient::Format::Lrc);
        QCOMPARE(ready.at(0).at(4).toString(), QStringLiteral("SimpMusic"));
        // Late plain arrival must not produce a second emission.
        QTest::qWait(250);
        QCOMPARE(ready.count(), 1);
        QCOMPARE(failed.count(), 0);
        enableAllProviders();
    }

    // Parallel race: with no synced hit anywhere, the plain fallback
    // is emitted once every provider has settled — not before.
    void parallelPlainFallbackAfterAllSettle()
    {
        enableOnlyProviders({"lrclib", "simpmusic"});
        FakeNam nam;
        nam.lrclibBody = R"({"plainLyrics":"only plain words"})";
        nam.lrclibDelayMs = 5;
        nam.simpBody = R"({"data":[]})";
        nam.simpDelayMs = 60;

        LyricsClient client(&nam);
        QSignalSpy ready(&client, &LyricsClient::lyricsReady);
        QSignalSpy failed(&client, &LyricsClient::lyricsFailed);
        client.fetch(QStringLiteral("ParallelRaceArtist2"),
                     QStringLiteral("ParallelRaceSong2"), QString(), 200, QString());
        QVERIFY(ready.wait(3000));
        QCOMPARE(ready.count(), 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(ready.at(0).at(3).value<LyricsClient::Format>(), LyricsClient::Format::Plain);
        QCOMPARE(ready.at(0).at(4).toString(), QStringLiteral("LRCLIB"));
        enableAllProviders();
    }

    // YouLyPlus (Android parity): word-timed syllabus becomes
    // enhanced LRC with <mm:ss.mmm> word tags.
    void youLyPlusWordTimedBecomesEnhancedLrc()
    {
        const QByteArray body = R"({"type":"Word","lyrics":[
            {"time":1000,"duration":2000,"text":"Hello world","syllabus":[
                {"time":1000,"duration":900,"text":"Hello "},
                {"time":1900,"duration":900,"text":"world"}]},
            {"time":4000,"duration":1500,"text":"again","syllabus":[
                {"time":4000,"duration":1400,"text":"again"}]}]})";
        QCOMPARE(LyricsClient::parseYouLyPlusLyrics(body),
                 QStringLiteral("[00:01.000]<00:01.000>Hello <00:01.900>world\n"
                                "[00:04.000]<00:04.000>again"));
    }

    void youLyPlusLineTimedAndPlain()
    {
        const QByteArray lineTimed =
            R"({"type":"Line","lyrics":[{"time":2500,"text":"first"},{"time":5000,"text":"second"}]})";
        QCOMPARE(LyricsClient::parseYouLyPlusLyrics(lineTimed),
                 QStringLiteral("[00:02.500]first\n[00:05.000]second"));
        const QByteArray plain = R"({"lyrics":[{"text":" just "},{"text":"words"}]})";
        QCOMPARE(LyricsClient::parseYouLyPlusLyrics(plain), QStringLiteral("just\nwords"));
        QCOMPARE(LyricsClient::parseYouLyPlusLyrics(R"({"lyrics":[]})"), QString());
        QCOMPARE(LyricsClient::parseYouLyPlusLyrics("not json"), QString());
    }

    // YouTube auto-captions: rolling cues repeat the previous line;
    // only the new words are emitted, tags stripped, cues deduped.
    void vttRollingCuesBecomeLrc()
    {
        const QByteArray vtt =
            "WEBVTT\n\n"
            "00:00:01.000 --> 00:00:03.000\n<c>hello</c>\n\n"
            "00:00:03.000 --> 00:00:05.000\n<c>hello</c>\n<c>brave new</c>\n\n"
            "00:00:05.000 --> 00:00:07.000\n<c>hello brave new</c>\n<c>world</c>\n\n"
            "00:00:07.000 --> 00:00:09.000\n<c>hello brave new world</c>\n";
        QCOMPARE(LyricsClient::parseVttToLrc(vtt),
                 QStringLiteral("[00:01.00]hello\n[00:03.00]brave new\n[00:05.00]world"));
        QCOMPARE(LyricsClient::parseVttToLrc(""), QString());
        QCOMPARE(LyricsClient::parseVttToLrc("WEBVTT\n\nno cues here\n"), QString());
    }

    void androidParityProvidersRegistered()
    {
        QVERIFY(LyricsClient::allProviders().contains(QStringLiteral("youlyplus")));
        QVERIFY(LyricsClient::allProviders().contains(QStringLiteral("youtube")));
        QVERIFY(LyricsClient::allProviders().contains(QStringLiteral("lyricsovh")));
    }
};

QTEST_GUILESS_MAIN(TestLyricsMatch)
#include "tst_lyrics.moc"
