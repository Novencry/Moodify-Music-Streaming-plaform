#include "TagEditor.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QVector>

namespace moodify {
namespace {

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

// ---------- shared helpers ----------

bool copyRange(QFile &source, qint64 offset, qint64 length, QIODevice &target, QString *error)
{
    static constexpr qint64 kChunk = 64 * 1024;
    if (!source.seek(offset)) {
        if (error)
            *error = QStringLiteral("Could not read audio data");
        return false;
    }
    qint64 remaining = length;
    while (remaining > 0) {
        const QByteArray chunk = source.read(qMin(remaining, kChunk));
        if (chunk.isEmpty() || target.write(chunk) != chunk.size()) {
            if (error)
                *error = QStringLiteral("Could not write audio data");
            return false;
        }
        remaining -= chunk.size();
    }
    return true;
}

QString decodeId3Text(const QByteArray &payload)
{
    if (payload.isEmpty())
        return {};
    const quint8 encoding = quint8(payload.at(0));
    const QByteArray body = payload.mid(1);
    QString text;
    switch (encoding) {
    case 0:
        text = QString::fromLatin1(body);
        break;
    case 1:
    case 2: {
        // UTF-16: encoding 1 carries a BOM (BE: FE FF, LE: FF FE),
        // encoding 2 is BE without one. Assemble code units by hand
        // for the BE forms (QString::fromUtf16 assumes native LE).
        const auto *bytes = reinterpret_cast<const uchar *>(body.constData());
        int offset = 0;
        bool bigEndian = encoding == 2;
        if (encoding == 1 && body.size() >= 2) {
            if (bytes[0] == 0xFE && bytes[1] == 0xFF) {
                bigEndian = true;
                offset = 2;
            } else if (bytes[0] == 0xFF && bytes[1] == 0xFE) {
                offset = 2;
            }
        }
        const int units = (body.size() - offset) / 2;
        text.resize(units);
        for (int i = 0; i < units; ++i) {
            const int at = offset + 2 * i;
            text[i] = bigEndian
                ? QChar(quint16(bytes[at]) << 8 | quint16(bytes[at + 1]))
                : QChar(quint16(bytes[at]) | quint16(bytes[at + 1]) << 8);
        }
        break;
    }
    case 3:
    default:
        text = QString::fromUtf8(body);
        break;
    }
    // Values are NUL-terminated (and may carry padding NULs).
    const int nul = text.indexOf(QChar('\0'));
    if (nul >= 0)
        text.truncate(nul);
    return text.trimmed();
}

QByteArray encodeId3TextUtf16(const QString &value)
{
    QByteArray out;
    out.append(char(1)); // UTF-16 with BOM
    out.append(char(0xFE));
    out.append(char(0xFF));
    for (const QChar ch : value) {
        const ushort unit = ch.unicode();
        out.append(char(unit >> 8));
        out.append(char(unit & 0xFF));
    }
    return out;
}

// ---------- MP3 / ID3v2 ----------

struct Mp3Frame {
    QByteArray id;
    QByteArray payload; // frame body only (no header)
};

struct Mp3Tag {
    bool present = false;
    int versionMajor = 3;
    qint64 audioOffset = 0; // first byte after tag (incl. footer if any)
    QVector<Mp3Frame> frames; // in file order
    bool hasV1 = false;
    QString v1Title;
    QString v1Artist;
    QString v1Album;
};

quint32 synchsafeToInt(const QByteArray &bytes)
{
    return (quint32(quint8(bytes.at(0))) << 21) | (quint32(quint8(bytes.at(1))) << 14)
        | (quint32(quint8(bytes.at(2))) << 7) | quint32(quint8(bytes.at(3)));
}

QByteArray intToSynchsafe(quint32 value)
{
    QByteArray out;
    out.append(char((value >> 21) & 0x7F));
    out.append(char((value >> 14) & 0x7F));
    out.append(char((value >> 7) & 0x7F));
    out.append(char(value & 0x7F));
    return out;
}

quint32 be32(const QByteArray &data, int offset)
{
    return (quint32(quint8(data.at(offset))) << 24) | (quint32(quint8(data.at(offset + 1))) << 16)
        | (quint32(quint8(data.at(offset + 2))) << 8) | quint32(quint8(data.at(offset + 3)));
}

bool parseMp3Tag(QFile &file, Mp3Tag *tag, QString *error)
{
    *tag = Mp3Tag{};
    const qint64 fileSize = file.size();

    // ID3v1 trailer (last 128 bytes).
    if (fileSize >= 128 && file.seek(fileSize - 128)) {
        const QByteArray trailer = file.read(128);
        if (trailer.startsWith("TAG")) {
            tag->hasV1 = true;
            const auto field = [&trailer](int offset, int length) {
                return QString::fromLatin1(trailer.mid(offset, length)).trimmed();
            };
            tag->v1Title = field(3, 30);
            tag->v1Artist = field(33, 30);
            tag->v1Album = field(63, 30);
        }
    }

    if (!file.seek(0) || file.read(3) != "ID3")
        return true; // no ID3v2 tag; audio starts at 0
    tag->present = true;
    const QByteArray version = file.read(2);
    const QByteArray flagBytes = file.read(1);
    const QByteArray sizeBytes = file.read(4);
    if (version.size() != 2 || flagBytes.size() != 1 || sizeBytes.size() != 4)
        return fail(error, QStringLiteral("Truncated ID3 header"));
    tag->versionMajor = quint8(version.at(0));
    const quint8 flags = quint8(flagBytes.at(0));
    const qint64 tagSize = synchsafeToInt(sizeBytes);
    qint64 cursor = 10;
    const qint64 tagEnd = 10 + tagSize + ((flags & 0x10) ? 10 : 0); // footer
    tag->audioOffset = tagEnd;

    if ((flags & 0x40) != 0) {
        // Extended header: v2.3 size excludes the 4 size bytes, v2.4 includes them.
        const QByteArray extSize = file.read(4);
        if (extSize.size() != 4)
            return fail(error, QStringLiteral("Truncated ID3 extended header"));
        const qint64 skip = tag->versionMajor >= 4 ? synchsafeToInt(extSize)
                                                   : qint64(be32(extSize, 0)) + 4;
        cursor += skip;
        if (!file.seek(cursor))
            return fail(error, QStringLiteral("Truncated ID3 extended header"));
    }

    const bool unsync = (flags & 0x80) != 0;
    while (cursor + 10 <= 10 + tagSize) {
        if (!file.seek(cursor))
            break;
        const QByteArray header = file.read(10);
        if (header.size() != 10 || header.at(0) == 0)
            break; // padding
        const QByteArray id = header.left(4);
        const qint64 frameSize = tag->versionMajor >= 4 ? synchsafeToInt(header.mid(4, 4))
                                                        : be32(header, 4);
        if (frameSize < 0 || cursor + 10 + frameSize > 10 + tagSize)
            break; // corrupt tail: stop, keep frames read so far
        QByteArray payload = file.read(frameSize);
        if (unsync) {
            QByteArray cleaned;
            cleaned.reserve(payload.size());
            for (int i = 0; i < payload.size(); ++i) {
                cleaned.append(payload.at(i));
                if (payload.at(i) == char(0xFF) && i + 1 < payload.size()
                    && payload.at(i + 1) == char(0x00))
                    ++i; // drop the escape NUL
            }
            payload = cleaned;
        }
        // Raw frame stored in v2.3 form on write; keep payload as-is.
        tag->frames.append({id, payload});
        cursor += 10 + frameSize;
    }
    return true;
}

void applyMp3Frame(const Mp3Frame &frame, AudioTags *tags)
{
    const QByteArray &id = frame.id;
    if (id == "TIT2")
        tags->title = decodeId3Text(frame.payload);
    else if (id == "TPE1")
        tags->artist = decodeId3Text(frame.payload);
    else if (id == "TALB")
        tags->album = decodeId3Text(frame.payload);
    else if (id == "APIC" && frame.payload.size() > 3) {
        const quint8 encoding = quint8(frame.payload.at(0));
        int pos = 1;
        const int mimeEnd = frame.payload.indexOf('\0', pos);
        if (mimeEnd < 0)
            return;
        tags->coverMime = QString::fromLatin1(frame.payload.mid(pos, mimeEnd - pos));
        pos = mimeEnd + 1;
        if (pos >= frame.payload.size())
            return;
        ++pos; // picture type
        // Description is terminated per encoding (single NUL for
        // Latin1/UTF-8, double NUL for UTF-16 variants).
        if (encoding == 1 || encoding == 2) {
            while (pos + 1 < frame.payload.size()) {
                if (frame.payload.at(pos) == 0 && frame.payload.at(pos + 1) == 0) {
                    pos += 2;
                    break;
                }
                pos += 2;
            }
        } else {
            const int descEnd = frame.payload.indexOf('\0', pos);
            if (descEnd < 0)
                return;
            pos = descEnd + 1;
        }
        if (pos <= frame.payload.size())
            tags->coverImage = frame.payload.mid(pos);
    }
}

bool readMp3Tags(QFile &file, AudioTags *tags, QString *error)
{
    Mp3Tag tag;
    if (!parseMp3Tag(file, &tag, error))
        return false;
    for (const Mp3Frame &frame : tag.frames)
        applyMp3Frame(frame, tags);
    if (tags->title.isEmpty())
        tags->title = tag.v1Title;
    if (tags->artist.isEmpty())
        tags->artist = tag.v1Artist;
    if (tags->album.isEmpty())
        tags->album = tag.v1Album;
    return true;
}

QByteArray makeTextFrame(const char *id, const QString &value)
{
    QByteArray payload = encodeId3TextUtf16(value);
    QByteArray frame(id, 4);
    frame.append(intToSynchsafe(quint32(payload.size()))); // synchsafe works for v2.3 too
    frame.append(QByteArray("\x00\x00", 2));
    frame.append(payload);
    return frame;
}

QByteArray makeFrame(const QByteArray &id, const QByteArray &payload)
{
    QByteArray frame = id;
    frame.append(intToSynchsafe(quint32(payload.size())));
    frame.append(QByteArray("\x00\x00", 2));
    frame.append(payload);
    return frame;
}

bool writeMp3Tags(QFile &source, const QString &path, const AudioTags &tags, bool replaceCover,
                  QString *error)
{
    Mp3Tag tag;
    if (!parseMp3Tag(source, &tag, error))
        return false;

    QByteArray frames;
    const auto idIs = [](const QByteArray &id, const char *want) {
        return id == QByteArray(want, 4);
    };
    bool wroteTitle = false, wroteArtist = false, wroteAlbum = false, wroteCover = false;
    for (const Mp3Frame &frame : tag.frames) {
        const bool isText = idIs(frame.id, "TIT2") || idIs(frame.id, "TPE1")
            || idIs(frame.id, "TALB");
        const bool isCover = idIs(frame.id, "APIC");
        if (isText || isCover) {
            if (isText) {
                const QString &value = idIs(frame.id, "TIT2") ? tags.title
                    : idIs(frame.id, "TPE1") ? tags.artist : tags.album;
                bool &wrote = idIs(frame.id, "TIT2") ? wroteTitle
                    : idIs(frame.id, "TPE1") ? wroteArtist : wroteAlbum;
                if (!wrote) {
                    frames.append(makeTextFrame(frame.id.constData(), value));
                    wrote = true;
                }
            } else if (!replaceCover) {
                frames.append(makeFrame(frame.id, frame.payload));
                wroteCover = true;
            } else if (!tags.coverImage.isEmpty() && !wroteCover) {
                QByteArray payload;
                payload.append(char(0)); // Latin1
                payload.append((tags.coverMime.isEmpty() ? QStringLiteral("image/jpeg")
                                                        : tags.coverMime).toLatin1());
                payload.append(char(0));
                payload.append(char(3)); // cover (front)
                payload.append(char(0)); // empty description
                payload.append(tags.coverImage);
                frames.append(makeFrame("APIC", payload));
                wroteCover = true;
            }
            continue; // owned frames are replaced, never duplicated
        }
        frames.append(makeFrame(frame.id, frame.payload)); // preserved verbatim
    }
    if (!wroteTitle)
        frames.append(makeTextFrame("TIT2", tags.title));
    if (!wroteArtist)
        frames.append(makeTextFrame("TPE1", tags.artist));
    if (!wroteAlbum)
        frames.append(makeTextFrame("TALB", tags.album));
    if (replaceCover && !tags.coverImage.isEmpty() && !wroteCover) {
        QByteArray payload;
        payload.append(char(0));
        payload.append((tags.coverMime.isEmpty() ? QStringLiteral("image/jpeg")
                                                : tags.coverMime).toLatin1());
        payload.append(char(0));
        payload.append(char(3));
        payload.append(char(0));
        payload.append(tags.coverImage);
        frames.append(makeFrame("APIC", payload));
    }

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return fail(error, QStringLiteral("Could not open %1 for writing").arg(path));
    QByteArray header("ID3", 3);
    header.append(char(4)); // v2.4 (synchsafe frame sizes, as written below)
    header.append(char(0));
    header.append(char(0)); // flags
    header.append(intToSynchsafe(quint32(frames.size())));
    if (out.write(header) != header.size() || out.write(frames) != frames.size())
        return fail(error, QStringLiteral("Writing tags failed"));
    if (!copyRange(source, tag.audioOffset, source.size() - tag.audioOffset, out, error))
        return false;
    // Windows cannot replace a file still open by the source handle.
    source.close();
    if (!out.commit())
        return fail(error, QStringLiteral("Could not commit tag changes"));
    return true;
}

// ---------- FLAC ----------

struct FlacBlock {
    quint8 type = 0;
    qint64 offset = 0; // start of block data in the source file
    qint64 length = 0;
    QByteArray data; // only held for comment/picture blocks
};

bool readFlacBlocks(QFile &file, QVector<FlacBlock> *blocks, qint64 *audioOffset,
                    QString *error)
{
    if (!file.seek(0) || file.read(4) != "fLaC")
        return fail(error, QStringLiteral("Not a FLAC stream"));
    qint64 cursor = 4;
    while (true) {
        if (!file.seek(cursor))
            return fail(error, QStringLiteral("Truncated FLAC metadata"));
        const QByteArray header = file.read(4);
        if (header.size() != 4)
            return fail(error, QStringLiteral("Truncated FLAC metadata"));
        const quint8 type = quint8(header.at(0)) & 0x7F;
        const bool last = (quint8(header.at(0)) & 0x80) != 0;
        const qint64 length = (qint64(quint8(header.at(1))) << 16)
            | (qint64(quint8(header.at(2))) << 8) | qint64(quint8(header.at(3)));
        FlacBlock block;
        block.type = type;
        block.offset = cursor + 4;
        block.length = length;
        if (type == 4 || type == 6) { // comment / picture: held in memory
            block.data = file.read(length);
            if (block.data.size() != length)
                return fail(error, QStringLiteral("Truncated FLAC metadata block"));
        }
        blocks->append(block);
        cursor += 4 + length;
        if (last)
            break;
        if (cursor >= file.size())
            return fail(error, QStringLiteral("FLAC metadata never terminates"));
    }
    *audioOffset = cursor;
    return true;
}

quint32 le32(const QByteArray &data, int offset)
{
    return quint32(quint8(data.at(offset))) | (quint32(quint8(data.at(offset + 1))) << 8)
        | (quint32(quint8(data.at(offset + 2))) << 16)
        | (quint32(quint8(data.at(offset + 3))) << 24);
}

void appendLe32(QByteArray &out, quint32 value)
{
    out.append(char(value & 0xFF));
    out.append(char((value >> 8) & 0xFF));
    out.append(char((value >> 16) & 0xFF));
    out.append(char((value >> 24) & 0xFF));
}

void appendBe32(QByteArray &out, quint32 value)
{
    out.append(char((value >> 24) & 0xFF));
    out.append(char((value >> 16) & 0xFF));
    out.append(char((value >> 8) & 0xFF));
    out.append(char(value & 0xFF));
}

struct VorbisComment {
    QByteArray vendor;
    QVector<QPair<QString, QString>> fields; // KEY (upper) -> value, file order
};

bool parseVorbisComment(const QByteArray &data, VorbisComment *out)
{
    int pos = 0;
    const auto need = [&pos, &data](int count) { return pos + count <= data.size(); };
    if (!need(4))
        return false;
    const quint32 vendorLength = le32(data, pos);
    pos += 4;
    if (!need(int(vendorLength)))
        return false;
    out->vendor = data.mid(pos, int(vendorLength));
    pos += int(vendorLength);
    if (!need(4))
        return false;
    const quint32 count = le32(data, pos);
    pos += 4;
    for (quint32 i = 0; i < count; ++i) {
        if (!need(4))
            return false;
        const quint32 length = le32(data, pos);
        pos += 4;
        if (!need(int(length)))
            return false;
        const QString field = QString::fromUtf8(data.mid(pos, int(length)));
        pos += int(length);
        const int eq = field.indexOf(QLatin1Char('='));
        if (eq > 0)
            out->fields.append({field.left(eq).toUpper(), field.mid(eq + 1)});
    }
    return true;
}

QByteArray buildVorbisComment(const VorbisComment &comment)
{
    QByteArray out;
    appendLe32(out, quint32(comment.vendor.size()));
    out.append(comment.vendor);
    appendLe32(out, quint32(comment.fields.size()));
    for (const auto &field : comment.fields) {
        const QByteArray text = (field.first + QLatin1Char('=') + field.second).toUtf8();
        appendLe32(out, quint32(text.size()));
        out.append(text);
    }
    return out;
}

void applyFlacPicture(const QByteArray &data, AudioTags *tags)
{
    int pos = 0;
    const auto need = [&pos, &data](int count) { return pos + count <= data.size(); };
    const auto be32At = [&data](int offset) {
        return (quint32(quint8(data.at(offset))) << 24)
            | (quint32(quint8(data.at(offset + 1))) << 16)
            | (quint32(quint8(data.at(offset + 2))) << 8) | quint32(quint8(data.at(offset + 3)));
    };
    if (!need(32))
        return;
    pos += 4; // picture type
    const quint32 mimeLength = be32At(pos);
    pos += 4;
    if (!need(int(mimeLength)))
        return;
    tags->coverMime = QString::fromLatin1(data.mid(pos, int(mimeLength)));
    pos += int(mimeLength);
    if (!need(4))
        return;
    const quint32 descLength = be32At(pos);
    pos += 4 + int(descLength) + 16; // skip desc + w/h/depth/colors
    if (!need(4))
        return;
    const quint32 imageLength = be32At(pos);
    pos += 4;
    if (!need(int(imageLength)))
        return;
    tags->coverImage = data.mid(pos, int(imageLength));
}

QByteArray buildFlacPicture(const AudioTags &tags)
{
    QByteArray out;
    appendBe32(out, 3); // cover (front)
    const QByteArray mime =
        (tags.coverMime.isEmpty() ? QStringLiteral("image/jpeg") : tags.coverMime).toLatin1();
    appendBe32(out, quint32(mime.size()));
    out.append(mime);
    appendBe32(out, 0); // description
    appendBe32(out, 0); // width
    appendBe32(out, 0); // height
    appendBe32(out, 24); // depth
    appendBe32(out, 0); // colors
    appendBe32(out, quint32(tags.coverImage.size()));
    out.append(tags.coverImage);
    return out;
}

bool readFlacTags(QFile &file, AudioTags *tags, QString *error)
{
    QVector<FlacBlock> blocks;
    qint64 audioOffset = 0;
    if (!readFlacBlocks(file, &blocks, &audioOffset, error))
        return false;
    for (const FlacBlock &block : blocks) {
        if (block.type == 4) {
            VorbisComment comment;
            if (parseVorbisComment(block.data, &comment)) {
                for (const auto &field : comment.fields) {
                    if (field.first == QLatin1String("TITLE"))
                        tags->title = field.second;
                    else if (field.first == QLatin1String("ARTIST"))
                        tags->artist = field.second;
                    else if (field.first == QLatin1String("ALBUM"))
                        tags->album = field.second;
                }
            }
        } else if (block.type == 6 && tags->coverImage.isEmpty()) {
            applyFlacPicture(block.data, tags);
        }
    }
    return true;
}

bool writeFlacTags(QFile &source, const QString &path, const AudioTags &tags, bool replaceCover,
                   QString *error)
{
    QVector<FlacBlock> blocks;
    qint64 audioOffset = 0;
    if (!readFlacBlocks(source, &blocks, &audioOffset, error))
        return false;

    VorbisComment comment;
    comment.vendor = QByteArrayLiteral("Moodify");
    bool haveCommentBlock = false;
    for (const FlacBlock &block : blocks) {
        if (block.type == 4) {
            VorbisComment parsed;
            if (parseVorbisComment(block.data, &parsed)) {
                comment = parsed;
                haveCommentBlock = true;
            }
            break;
        }
    }
    const auto setField = [&comment](const char *key, const QString &value) {
        for (auto &field : comment.fields) {
            if (field.first == QLatin1String(key)) {
                field.second = value;
                return;
            }
        }
        comment.fields.append({QString::fromLatin1(key), value});
    };
    setField("TITLE", tags.title);
    setField("ARTIST", tags.artist);
    setField("ALBUM", tags.album);
    const QByteArray commentData = buildVorbisComment(comment);
    const QByteArray pictureData =
        (replaceCover && !tags.coverImage.isEmpty()) ? buildFlacPicture(tags) : QByteArray{};
    constexpr qint64 kFlacMaxBlockLength = (qint64(1) << 24) - 1;
    if (pictureData.size() > kFlacMaxBlockLength)
        return fail(error, QStringLiteral("Cover image is too large for a FLAC file (16 MiB limit)"));
    if (commentData.size() > kFlacMaxBlockLength)
        return fail(error, QStringLiteral("Tag text is too large for a FLAC file"));

    // Stream order: STREAMINFO (and any other preserved blocks) in file
    // order, comment at the first comment block's slot (or appended),
    // picture likewise; the last emitted block gets the final flag.
    struct OutBlock {
        quint8 type = 0;
        QByteArray inlineData; // empty for preserved (copied) blocks
        qint64 sourceOffset = -1;
        qint64 length = 0;
    };
    QVector<OutBlock> outBlocks;
    bool wroteComment = false;
    bool wrotePicture = false;
    for (const FlacBlock &block : blocks) {
        if (block.type == 4) {
            if (!wroteComment) {
                outBlocks.append({4, commentData, -1, qint64(commentData.size())});
                wroteComment = true;
            }
            continue;
        }
        if (block.type == 6) {
            if (replaceCover) {
                if (!pictureData.isEmpty() && !wrotePicture) {
                    outBlocks.append({6, pictureData, -1, qint64(pictureData.size())});
                    wrotePicture = true;
                }
                continue; // replaced or removed
            }
            outBlocks.append({block.type, {}, block.offset, block.length});
            continue;
        }
        outBlocks.append({block.type, {}, block.offset, block.length});
    }
    if (!wroteComment) {
        outBlocks.insert(outBlocks.size() > 0 ? 1 : 0,
                         {4, commentData, -1, qint64(commentData.size())});
    }
    if (replaceCover && !pictureData.isEmpty() && !wrotePicture)
        outBlocks.append({6, pictureData, -1, qint64(pictureData.size())});
    Q_UNUSED(haveCommentBlock);

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return fail(error, QStringLiteral("Could not open %1 for writing").arg(path));
    if (out.write("fLaC", 4) != 4)
        return fail(error, QStringLiteral("Writing tags failed"));
    for (int i = 0; i < outBlocks.size(); ++i) {
        const OutBlock &block = outBlocks.at(i);
        QByteArray header;
        header.append(char(block.type | (i + 1 == outBlocks.size() ? 0x80 : 0x00)));
        header.append(char((block.length >> 16) & 0xFF));
        header.append(char((block.length >> 8) & 0xFF));
        header.append(char(block.length & 0xFF));
        if (out.write(header) != header.size())
            return fail(error, QStringLiteral("Writing tags failed"));
        if (block.sourceOffset >= 0) {
            if (!copyRange(source, block.sourceOffset, block.length, out, error))
                return false;
        } else if (out.write(block.inlineData) != block.inlineData.size()) {
            return fail(error, QStringLiteral("Writing tags failed"));
        }
    }
    if (!copyRange(source, audioOffset, source.size() - audioOffset, out, error))
        return false;
    // Windows cannot replace a file still open by the source handle.
    source.close();
    if (!out.commit())
        return fail(error, QStringLiteral("Could not commit tag changes"));
    return true;
}

} // namespace

TagFormat tagFormatForFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return TagFormat::Unsupported;
    if (file.read(3) == "ID3")
        return TagFormat::Mp3;
    if (file.seek(0) && file.read(4) == "fLaC")
        return TagFormat::Flac;
    // Extension fallback for tagless MP3s (no ID3 header): still editable
    // (a fresh ID3v2.3 tag is written at the front).
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("mp3"))
        return TagFormat::Mp3;
    if (suffix == QLatin1String("flac"))
        return TagFormat::Flac;
    return TagFormat::Unsupported;
}

bool readAudioTags(const QString &path, AudioTags *out, QString *error)
{
    if (!out)
        return fail(error, QStringLiteral("internal error: null output"));
    *out = AudioTags{};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, QStringLiteral("Could not open %1").arg(path));
    switch (tagFormatForFile(path)) {
    case TagFormat::Mp3:
        return readMp3Tags(file, out, error);
    case TagFormat::Flac:
        return readFlacTags(file, out, error);
    case TagFormat::Unsupported:
        return fail(error, QStringLiteral("Tag editing supports MP3 and FLAC files"));
    }
    return false;
}

bool writeAudioTags(const QString &path, const AudioTags &tags, bool replaceCover,
                    QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, QStringLiteral("Could not open %1").arg(path));
    switch (tagFormatForFile(path)) {
    case TagFormat::Mp3:
        return writeMp3Tags(file, path, tags, replaceCover, error);
    case TagFormat::Flac:
        return writeFlacTags(file, path, tags, replaceCover, error);
    case TagFormat::Unsupported:
        return fail(error, QStringLiteral("Tag editing supports MP3 and FLAC files"));
    }
    return false;
}

} // namespace moodify
