#include "YtDlp.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QSignalSpy>
#include <QThreadPool>
#include <QtTest>

using namespace moodify;

// YtDlp::parseSearchJson is the pure parser behind the off-thread
// search path: feed it canned yt-dlp --dump-single-json payloads and
// verify the Track mapping (incl. the "- Topic" channel suffix and
// the hqdefault thumbnail preference), the failure shape, empty
// results, concurrent parses from pool threads, and that an empty
// search()/cancelSearch() never emits stale signals.
class TestSearchParse : public QObject
{
    Q_OBJECT

private:
    // One-entry yt-dlp payload built with QJsonDocument (moc cannot
    // lex raw-string literals, so no R"(...)" JSON in this file).
    static QByteArray payloadFor(const QString &id, const QString &title)
    {
        QJsonObject defaultThumb;
        defaultThumb.insert(QStringLiteral("url"),
                            QStringLiteral("https://i.ytimg.com/vi/%1/default.jpg").arg(id));
        QJsonObject hqThumb;
        hqThumb.insert(QStringLiteral("url"),
                       QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(id));
        QJsonObject entry;
        entry.insert(QStringLiteral("id"), id);
        entry.insert(QStringLiteral("title"), title);
        entry.insert(QStringLiteral("uploader"), QStringLiteral("Some Artist - Topic"));
        entry.insert(QStringLiteral("duration"), 213);
        entry.insert(QStringLiteral("thumbnails"), QJsonArray({defaultThumb, hqThumb}));
        QJsonObject root;
        root.insert(QStringLiteral("entries"), QJsonArray({entry}));
        return QJsonDocument(root).toJson();
    }

private slots:
    void parsesEntries()
    {
        QVector<Track> tracks;
        QString error;
        QVERIFY(YtDlp::parseSearchJson(
            payloadFor(QStringLiteral("abc123"), QStringLiteral("A Song")), tracks, error));
        QVERIFY(error.isEmpty());
        QCOMPARE(tracks.size(), 1);
        QCOMPARE(tracks.first().id, QStringLiteral("abc123"));
        QCOMPARE(tracks.first().title, QStringLiteral("A Song"));
        QCOMPARE(tracks.first().artist, QStringLiteral("Some Artist"));
        QCOMPARE(tracks.first().durationSec, 213);
        QCOMPARE(tracks.first().artworkUrl,
                 QStringLiteral("https://i.ytimg.com/vi/abc123/hqdefault.jpg"));
        QCOMPARE(tracks.first().source, TrackSource::YouTube);
    }

    void rejectsInvalidJson()
    {
        QVector<Track> tracks;
        QString error;
        QVERIFY(!YtDlp::parseSearchJson(QByteArrayLiteral("not json"), tracks, error));
        QVERIFY(!error.isEmpty());
        QVERIFY(tracks.isEmpty());
        QVERIFY(!YtDlp::parseSearchJson(QByteArrayLiteral("[1,2]"), tracks, error));
    }

    void emptyEntries()
    {
        QVector<Track> tracks;
        QString error;
        QVERIFY(YtDlp::parseSearchJson(QByteArrayLiteral("{\"entries\":[]}"), tracks, error));
        QVERIFY(tracks.isEmpty());
    }

    void parsesConcurrently()
    {
        // The parser runs on thread-pool workers (several YtDlp
        // instances in parallel): hammer it from the whole pool and
        // require every result to be intact.
        constexpr int kTasks = 64;
        QMutex mutex;
        QVector<int> doneCounts(kTasks, 0);
        QThreadPool pool;
        pool.setMaxThreadCount(8);
        for (int i = 0; i < kTasks; ++i) {
            pool.start([&pool, &mutex, &doneCounts, i] {
                const QString id = QStringLiteral("vid%1").arg(i % 8);
                QVector<Track> tracks;
                QString error;
                const bool ok = YtDlp::parseSearchJson(
                    payloadFor(id, QStringLiteral("Song %1").arg(i % 8)), tracks, error);
                QMutexLocker lock(&mutex);
                if (ok && tracks.size() == 1 && tracks.first().id == id
                    && tracks.first().artist == QStringLiteral("Some Artist"))
                    ++doneCounts[i];
            });
        }
        QVERIFY(pool.waitForDone(30000));
        for (int i = 0; i < kTasks; ++i)
            QCOMPARE(doneCounts.at(i), 1);
    }

    void emptySearchEmitsNothing()
    {
        YtDlp yt;
        QSignalSpy finishedSpy(&yt, &YtDlp::searchFinished);
        QSignalSpy failedSpy(&yt, &YtDlp::searchFailed);
        yt.search(QStringLiteral("   "));
        yt.cancelSearch();
        QCoreApplication::processEvents();
        QCOMPARE(finishedSpy.count(), 0);
        QCOMPARE(failedSpy.count(), 0);
    }
};

QTEST_GUILESS_MAIN(TestSearchParse)
#include "tst_searchparse.moc"
