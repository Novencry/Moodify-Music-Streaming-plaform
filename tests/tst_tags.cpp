#include "TagEditor.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace moodify;

namespace {

void appendBe32(QByteArray &out, quint32 value)
{
    out.append(char((value >> 24) & 0xFF));
    out.append(char((value >> 16) & 0xFF));
    out.append(char((value >> 8) & 0xFF));
    out.append(char(value & 0xFF));
}

void appendLe32(QByteArray &out, quint32 value)
{
    out.append(char(value & 0xFF));
    out.append(char((value >> 8) & 0xFF));
    out.append(char((value >> 16) & 0xFF));
    out.append(char((value >> 24) & 0xFF));
}

QByteArray synchsafe(quint32 value)
{
    QByteArray out;
    out.append(char((value >> 21) & 0x7F));
    out.append(char((value >> 14) & 0x7F));
    out.append(char((value >> 7) & 0x7F));
    out.append(char(value & 0x7F));
    return out;
}

QByteArray utf16Bom(const QString &text)
{
    QByteArray out;
    out.append(char(1));
    out.append(char(0xFE));
    out.append(char(0xFF));
    for (const QChar ch : text) {
        out.append(char(ch.unicode() >> 8));
        out.append(char(ch.unicode() & 0xFF));
    }
    return out;
}

QByteArray utf16Be(const QString &text)
{
    QByteArray out;
    out.append(char(2));
    for (const QChar ch : text) {
        out.append(char(ch.unicode() >> 8));
        out.append(char(ch.unicode() & 0xFF));
    }
    return out;
}

QByteArray frame23(const char *id, const QByteArray &payload)
{
    QByteArray frame(id, 4);
    appendBe32(frame, quint32(payload.size()));
    frame.append(QByteArray("\x00\x00", 2));
    frame.append(payload);
    return frame;
}

QByteArray buildMp3Fixture()
{
    QByteArray frames;
    frames += frame23("TIT2", utf16Bom(QStringLiteral("Old Title")));
    frames += frame23("TPE1", utf16Be(QStringLiteral("Old Artist")));
    QByteArray albumPayload;
    albumPayload.append(char(3));
    albumPayload += QByteArrayLiteral("Old Album");
    frames += frame23("TALB", albumPayload);
    QByteArray genrePayload;
    genrePayload.append(char(0));
    genrePayload += QByteArrayLiteral("Rock");
    frames += frame23("TCON", genrePayload);

    QByteArray file("ID3", 3);
    file.append(char(3));
    file.append(char(0));
    file.append(char(0));
    file.append(synchsafe(quint32(frames.size())));
    file += frames;
    file += QByteArrayLiteral("FAKEAUDIO");
    file.append(char(0xFF));
    file.append(char(0xFB));
    file += QByteArrayLiteral("payload-bytes");
    // ID3v1 trailer with different values: v2 must win on read.
    QByteArray trailer(128, '\0');
    trailer.replace(0, 3, "TAG");
    trailer.replace(3, 8, "V1 Title");
    file += trailer;
    return file;
}

QByteArray buildFlacFixture()
{
    QByteArray file("fLaC", 4);
    // STREAMINFO block (34 zero bytes), not last.
    file.append(char(0x00));
    file.append(QByteArray("\x00\x00\x22", 3));
    file.append(QByteArray(34, '\0'));
    // VORBIS_COMMENT block (last): vendor "fixture", TITLE + GENRE.
    QByteArray comment;
    appendLe32(comment, 7);
    comment += QByteArrayLiteral("fixture");
    appendLe32(comment, 2);
    const QByteArray title = QByteArrayLiteral("TITLE=Old Song");
    appendLe32(comment, quint32(title.size()));
    comment += title;
    const QByteArray genre = QByteArrayLiteral("GENRE=Jazz");
    appendLe32(comment, quint32(genre.size()));
    comment += genre;
    file.append(char(0x84)); // type 4 + last-block flag
    file.append(char((comment.size() >> 16) & 0xFF));
    file.append(char((comment.size() >> 8) & 0xFF));
    file.append(char(comment.size() & 0xFF));
    file += comment;
    file += QByteArrayLiteral("FLACAUDIOBYTES");
    return file;
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(bytes);
    return true;
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

} // namespace

class TestTags : public QObject
{
    Q_OBJECT

private slots:
    void mp3ReadWriteRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/song.mp3");
        QVERIFY(writeFile(path, buildMp3Fixture()));
        QCOMPARE(tagFormatForFile(path), TagFormat::Mp3);

        AudioTags tags;
        QString error;
        QVERIFY2(readAudioTags(path, &tags, &error), qPrintable(error));
        QCOMPARE(tags.title, QStringLiteral("Old Title"));
        QCOMPARE(tags.artist, QStringLiteral("Old Artist"));
        QCOMPARE(tags.album, QStringLiteral("Old Album"));

        AudioTags updated;
        updated.title = QStringLiteral("New Title");
        updated.artist = QStringLiteral("New Artist");
        updated.album = QStringLiteral("New Album");
        updated.coverImage = QByteArray("\x89PNG\r\n\x1a\nfake-png", 16);
        updated.coverMime = QStringLiteral("image/png");
        QVERIFY2(writeAudioTags(path, updated, true, &error), qPrintable(error));

        AudioTags reread;
        QVERIFY2(readAudioTags(path, &reread, &error), qPrintable(error));
        QCOMPARE(reread.title, QStringLiteral("New Title"));
        QCOMPARE(reread.artist, QStringLiteral("New Artist"));
        QCOMPARE(reread.album, QStringLiteral("New Album"));
        QCOMPARE(reread.coverMime, QStringLiteral("image/png"));
        QCOMPARE(reread.coverImage, updated.coverImage);

        const QByteArray bytes = readAll(path);
        QVERIFY(bytes.contains("FAKEAUDIO")); // audio payload preserved
        QVERIFY(bytes.contains("TCON")); // unknown frames preserved
        QVERIFY(bytes.contains("Rock"));
    }

    void flacReadWriteRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/song.flac");
        QVERIFY(writeFile(path, buildFlacFixture()));
        QCOMPARE(tagFormatForFile(path), TagFormat::Flac);

        AudioTags tags;
        QString error;
        QVERIFY2(readAudioTags(path, &tags, &error), qPrintable(error));
        QCOMPARE(tags.title, QStringLiteral("Old Song"));

        AudioTags updated;
        updated.title = QStringLiteral("New Song");
        updated.artist = QStringLiteral("New Artist");
        updated.album = QStringLiteral("New Album");
        updated.coverImage = QByteArray("\x89PNG\r\n\x1a\nfake-png", 16);
        updated.coverMime = QStringLiteral("image/png");
        QVERIFY2(writeAudioTags(path, updated, true, &error), qPrintable(error));

        AudioTags reread;
        QVERIFY2(readAudioTags(path, &reread, &error), qPrintable(error));
        QCOMPARE(reread.title, QStringLiteral("New Song"));
        QCOMPARE(reread.artist, QStringLiteral("New Artist"));
        QCOMPARE(reread.album, QStringLiteral("New Album"));
        QCOMPARE(reread.coverImage, updated.coverImage);

        const QByteArray bytes = readAll(path);
        QVERIFY(bytes.startsWith("fLaC"));
        QVERIFY(bytes.contains("FLACAUDIOBYTES"));
        QVERIFY(bytes.contains("GENRE=Jazz")); // unrelated comments preserved
        // STREAMINFO (34-byte block 0) still right after the magic.
        QCOMPARE(quint8(bytes.at(4)) & 0x7F, 0);
    }

    void flacOversizedPictureIsRejectedNotTruncated()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/big.flac");
        const QByteArray original = buildFlacFixture();
        QVERIFY(writeFile(path, original));

        AudioTags updated;
        updated.title = QStringLiteral("New Song");
        updated.coverImage = QByteArray(1 << 24, 'x');
        updated.coverMime = QStringLiteral("image/png");
        QString error;
        QVERIFY(!writeAudioTags(path, updated, true, &error));
        QVERIFY(error.contains(QStringLiteral("too large")));
        QCOMPARE(readAll(path), original);
        QVERIFY(!writeAudioTags(path, updated, true, nullptr));
        QCOMPARE(readAll(path), original);
    }

    void truncatedId3HeaderFailsCleanlyWithoutErrorPointer()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QStringList contents = {QStringLiteral("ID3"), QStringLiteral("ID3\x04"),
                                      QStringLiteral("ID3\x04\x00\x00")};
        for (const QString &content : contents) {
            const QString path = dir.path() + QStringLiteral("/trunc.mp3");
            QVERIFY(writeFile(path, content.toLatin1()));
            AudioTags tags;
            QVERIFY(!readAudioTags(path, &tags, nullptr));
            QVERIFY(!writeAudioTags(path, tags, false, nullptr));
        }
    }

    void unsupportedFilesRejected()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/notes.wav");
        QVERIFY(writeFile(path, QByteArrayLiteral("RIFF....WAVE")));
        QCOMPARE(tagFormatForFile(path), TagFormat::Unsupported);
        AudioTags tags;
        QString error;
        QVERIFY(!readAudioTags(path, &tags, &error));
        QVERIFY(!writeAudioTags(path, tags, false, &error));
    }
};

QTEST_GUILESS_MAIN(TestTags)
#include "tst_tags.moc"
