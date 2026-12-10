#include "LyricsClient.h"
#include "PlayHistoryStore.h"
#include "YtDlp.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

using namespace moodify;

// Seeded random-input tests for the parsers that consume hostile data:
// yt-dlp search JSON, play-history JSON, and the lyrics candidate matcher.
//
// This is the portable counterpart to a libFuzzer harness (MSVC builds
// cannot link the libFuzzer runtime). It is deterministic: the same seed
// produces the same corpus on every run, and a failure prints the seed.
class TestFuzz : public QObject
{
    Q_OBJECT

private:
    struct Rng {
        quint64 state;
        explicit Rng(quint64 seed) : state(seed ? seed : 0x9E3779B97F4A7C15ULL) {}
        quint32 next()
        {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return quint32(state);
        }
        int bounded(int limit) { return limit <= 0 ? 0 : int(next() % quint32(limit)); }
        bool coin() { return (next() & 1u) != 0; }
    };

    static QByteArray randomBytes(Rng &rng, int maxSize)
    {
        const int size = rng.bounded(maxSize + 1);
        QByteArray bytes(size, '\0');
        for (int i = 0; i < size; ++i)
            bytes[i] = char(rng.next() & 0xFF);
        return bytes;
    }

    static QString randomString(Rng &rng)
    {
        static const char *const alphabet =
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 "
            "()[]{}<>\"'\\/:;,.!?-_+=*&^%$#@~\t\n\r\xC3\xA9\xE6\xAD\x8C";
        const int size = rng.bounded(60);
        QByteArray bytes;
        bytes.reserve(size);
        for (int i = 0; i < size; ++i) {
            // Two-byte UTF-8 fragments are intentional: parsers must cope
            // with truncated / invalid encoding too.
            if (rng.bounded(10) == 0) {
                bytes.append(char(0x80 | (rng.next() & 0x7F)));
            } else {
                const int index = rng.bounded(int(sizeof(alphabet) - 1));
                bytes.append(alphabet[index]);
            }
        }
        return QString::fromUtf8(bytes);
    }

    static QJsonValue randomValue(Rng &rng, int depth)
    {
        switch (rng.bounded(depth > 0 ? 7 : 5)) {
        case 0:
            return QJsonValue();
        case 1:
            return rng.coin();
        case 2:
            return QJsonValue(rng.bounded(1000000));
        case 3:
            return QJsonValue(randomString(rng));
        case 4:
            return QJsonValue(double(rng.next()) / 1000.0);
        case 5: {
            QJsonObject object;
            const int count = rng.bounded(4);
            static const char *const keys[] = {"id", "title", "url", "duration",
                                               "entries", "thumbnails", "uploader",
                                               "name", "artist", "source", "localFile"};
            for (int i = 0; i < count; ++i)
                object.insert(QString::fromLatin1(keys[rng.bounded(11)]),
                              randomValue(rng, depth - 1));
            return object;
        }
        default: {
            QJsonArray array;
            const int count = rng.bounded(4);
            for (int i = 0; i < count; ++i)
                array.append(randomValue(rng, depth - 1));
            return array;
        }
        }
    }

    static QByteArray randomJson(Rng &rng)
    {
        const QJsonValue value = randomValue(rng, 3);
        if (value.isArray())
            return QJsonDocument(value.toArray()).toJson();
        if (!value.isObject())
            return randomBytes(rng, 64); // scalar top levels as raw bytes
        return QJsonDocument(value.toObject()).toJson();
    }

    // Bit-level corruption of an otherwise valid payload: truncation,
    // byte flips and insertions. This is the most common real-world
    // corruption (interrupted downloads, torn writes) and reaches much
    // deeper into the parsers than wholly random bytes do.
    static QByteArray mutated(QByteArray payload, Rng &rng)
    {
        const int operations = 1 + rng.bounded(8);
        for (int i = 0; i < operations && !payload.isEmpty(); ++i) {
            switch (rng.bounded(4)) {
            case 0: // truncate
                payload.truncate(rng.bounded(payload.size()));
                break;
            case 1: // flip bits in one byte
                payload[rng.bounded(payload.size())] ^=
                    char(1u << rng.bounded(8));
                break;
            case 2: // insert a random byte
                payload.insert(rng.bounded(payload.size() + 1),
                               char(rng.next() & 0xFF));
                break;
            default: // overwrite a byte with a structural character
                payload[rng.bounded(payload.size())] =
                    "{}[]\",:0123456789 "[rng.bounded(16)];
                break;
            }
        }
        return payload;
    }

private slots:
    void searchJsonNeverCrashes_data()
    {
        QTest::addColumn<quint64>("seed");
        for (quint64 seed = 1; seed <= 6; ++seed) {
            const QByteArray name = "seed-" + QByteArray::number(seed);
            QTest::newRow(name.constData()) << seed;
        }
    }

    void searchJsonNeverCrashes()
    {
        QFETCH(quint64, seed);
        Rng rng(seed);
        for (int i = 0; i < 500; ++i) {
            QVector<Track> tracks;
            QString error;
            const QByteArray payload = randomBytes(rng, 4096);
            YtDlp::parseSearchJson(payload, tracks, error);
            // Truncation is the most common real-world corruption.
            if (!payload.isEmpty()) {
                const int cut = rng.bounded(payload.size());
                YtDlp::parseSearchJson(payload.left(cut), tracks, error);
            }
            YtDlp::parseSearchJson(randomJson(rng), tracks, error);
        }
    }

    void playHistoryJsonNeverCrashes()
    {
        Rng rng(0x5EED);
        for (int i = 0; i < 1500; ++i) {
            const QVector<Track> history = parsePlayHistoryJson(randomBytes(rng, 4096), 60);
            // The parser may only surface entries it accepted.
            for (const Track &track : history)
                QVERIFY(!track.title.trimmed().isEmpty());
            parsePlayHistoryJson(randomJson(rng), 60);
        }
    }

    void lyricsMatcherNeverCrashes()
    {
        Rng rng(0x1A2B3C5);
        for (int i = 0; i < 2000; ++i) {
            const QString artist = randomString(rng);
            const QString title = randomString(rng);
            const QString candidateArtist = randomString(rng);
            const QString candidateTitle = randomString(rng);
            const int duration = rng.bounded(2000) - 100;
            const int candidateDuration = rng.bounded(2000) - 100;
            const bool synced = rng.coin();
            const int score = LyricsClient::matchScore(artist, title, candidateArtist,
                                                       candidateTitle, duration,
                                                       candidateDuration, synced);
            QVERIFY(score >= -1000000 && score <= 1000000);
            LyricsClient::isPlausibleMatch(artist, title, candidateArtist, candidateTitle,
                                           duration, candidateDuration, synced);
        }
    }

    void validPayloadMutationsNeverCrash()
    {
        static const QByteArray validSearch =
            QByteArrayLiteral("{\"entries\":[{\"id\":\"abc123\",\"title\":\"One\","
                              "\"duration\":183,\"uploader\":\"Artist\","
                              "\"thumbnails\":[{\"url\":\"https://example.invalid/x.jpg\"}]}]}");
        static const QByteArray validHistory =
            QByteArrayLiteral("[{\"title\":\"One\",\"artist\":\"A\",\"duration\":183},"
                              "{\"title\":\"Two\",\"artist\":\"B\",\"duration\":97}]");
        Rng rng(0xB17C0DE);
        for (int i = 0; i < 2000; ++i) {
            QVector<Track> tracks;
            QString error;
            YtDlp::parseSearchJson(mutated(validSearch, rng), tracks, error);
            const QVector<Track> history =
                parsePlayHistoryJson(mutated(validHistory, rng), 60);
            for (const Track &track : history)
                QVERIFY(!track.title.trimmed().isEmpty());
        }
    }

    void cacheCycleHelpersNeverCrash()
    {
        Rng rng(0xCAC4E);
        for (int i = 0; i < 1000; ++i) {
            const QString fileName = randomString(rng);
            const QString id = YtDlp::cacheIdForFileName(fileName);
            const int dot = fileName.indexOf(QLatin1Char('.'));
            QCOMPARE(id, dot > 0 ? fileName.left(dot) : fileName);

            QStringList names;
            QStringList played;
            const int count = rng.bounded(8);
            for (int j = 0; j < count; ++j) {
                names << randomString(rng);
                if (rng.coin())
                    played << randomString(rng);
            }
            const bool allPlayed = YtDlp::allCacheFilesPlayed(names, played);
            if (names.isEmpty())
                QVERIFY(!allPlayed);
        }
        for (int i = -10; i < 20; ++i)
            QVERIFY(!YtDlp::audioFormatForQuality(i).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestFuzz)
#include "tst_fuzz.moc"
