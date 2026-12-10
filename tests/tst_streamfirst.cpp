#include "YtDlp.h"

#include <QtTest>

using namespace moodify;

class TestStreamFirst : public QObject
{
    Q_OBJECT

private slots:
    void parsesFirstHttpLine()
    {
        // `yt-dlp -g` prints exactly one URL on stdout in the simple case.
        QCOMPARE(YtDlp::parseStreamUrl("https://rr1---sn.googlevideo.com/videoplayback?expire=1&sig=x\n"),
                 QStringLiteral("https://rr1---sn.googlevideo.com/videoplayback?expire=1&sig=x"));
        // http (not only https) is accepted.
        QCOMPARE(YtDlp::parseStreamUrl("http://example.test/a.m4a\n"),
                 QStringLiteral("http://example.test/a.m4a"));
        // Case-insensitive scheme (defensive: yt-dlp always emits lower-case).
        QCOMPARE(YtDlp::parseStreamUrl("HTTPS://example.test/a.m4a"),
                 QStringLiteral("HTTPS://example.test/a.m4a"));
    }

    void skipsNoiseAndTrims()
    {
        // Warnings/progress noise before the URL (merged channels, odd
        // wrappers) must not shadow the real stream line.
        const QByteArray out =
            "WARNING: unable to extract …\n"
            "  https://example.test/real.m4a  \n"
            "https://example.test/second.m4a\n";
        QCOMPARE(YtDlp::parseStreamUrl(out), QStringLiteral("https://example.test/real.m4a"));
        // CRLF line endings (Windows process pipes) trim cleanly.
        QCOMPARE(YtDlp::parseStreamUrl("noise\r\nhttps://example.test/crlf.m4a\r\n"),
                 QStringLiteral("https://example.test/crlf.m4a"));
    }

    void emptyWhenNoUrl()
    {
        // The caller falls back to the download on every one of these.
        QCOMPARE(YtDlp::parseStreamUrl(""), QString());
        QCOMPARE(YtDlp::parseStreamUrl("ERROR: Video unavailable\n"), QString());
        QCOMPARE(YtDlp::parseStreamUrl("\n\n  \n"), QString());
        QCOMPARE(YtDlp::parseStreamUrl("ftp://example.test/a\n"), QString());
        // A URL embedded mid-line is not a stream line (yt-dlp -g prints
        // the URL alone); accepting it could play a webpage, not audio.
        QCOMPARE(YtDlp::parseStreamUrl("see https://example.test/page for details\n"), QString());
    }
};

QTEST_GUILESS_MAIN(TestStreamFirst)
#include "tst_streamfirst.moc"
