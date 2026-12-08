// LyricsClient precise matching: normalized title/artist identity
// plus duration must gate candidate acceptance — a synced wrong song
// (same title, different artist; cover/live variants) must not win.
#include <QtTest>

#include "LyricsClient.h"

using namespace moodify;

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
};

QTEST_GUILESS_MAIN(TestLyricsMatch)
#include "tst_lyrics.moc"
