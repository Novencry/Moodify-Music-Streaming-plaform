#include "ZipArchive.h"

#include <QDateTime>
#include <QVector>

namespace moodify {
namespace {

const quint32 kLocalHeaderSig = 0x04034b50;
const quint32 kCentralHeaderSig = 0x02014b50;
const quint32 kEndRecordSig = 0x06054b50;
const quint16 kVersion = 20;
const quint16 kUtf8Flag = 0x0800;

void appendU16(QByteArray &out, quint16 value)
{
    out.append(char(value & 0xFF));
    out.append(char((value >> 8) & 0xFF));
}

void appendU32(QByteArray &out, quint32 value)
{
    out.append(char(value & 0xFF));
    out.append(char((value >> 8) & 0xFF));
    out.append(char((value >> 16) & 0xFF));
    out.append(char((value >> 24) & 0xFF));
}

quint16 readU16(const QByteArray &data, int offset)
{
    return quint16(quint8(data.at(offset))) | (quint16(quint8(data.at(offset + 1))) << 8);
}

quint32 readU32(const QByteArray &data, int offset)
{
    return quint32(quint8(data.at(offset))) | (quint32(quint8(data.at(offset + 1))) << 8)
        | (quint32(quint8(data.at(offset + 2))) << 16)
        | (quint32(quint8(data.at(offset + 3))) << 24);
}

void dosDateTime(quint16 *timeOut, quint16 *dateOut)
{
    const QDateTime now = QDateTime::currentDateTime();
    const QDate date = now.date().year() >= 1980 ? now.date() : QDate(1980, 1, 1);
    *dateOut = quint16(((date.year() - 1980) << 9) | (date.month() << 5) | date.day());
    *timeOut = quint16((now.time().hour() << 11) | (now.time().minute() << 5)
                       | (now.time().second() / 2));
}

bool isSafeEntryName(const QString &name)
{
    if (name.isEmpty() || name.startsWith(QLatin1Char('/'))
        || name.startsWith(QLatin1Char('\\')))
        return false;
    if (name.size() >= 2 && name.at(1) == QLatin1Char(':')) // Windows drive
        return false;
    const QStringList parts = name.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        if (part == QLatin1String("..") || part.isEmpty())
            return false;
    }
    return true;
}

bool setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

} // namespace

quint32 zipCrc32(const QByteArray &data)
{
    static quint32 table[256];
    static bool initialized = false;
    if (!initialized) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 crc = i;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc & 1) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
            table[i] = crc;
        }
        initialized = true;
    }
    quint32 crc = 0xFFFFFFFFu;
    for (char byte : data)
        crc = table[(crc ^ quint8(byte)) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

bool writeStoredZip(const QVector<ZipEntry> &entries, QByteArray *outZip, QString *error)
{
    if (!outZip)
        return setError(error, QStringLiteral("internal error: null output"));
    if (entries.size() > 0xFFFF)
        return setError(error, QStringLiteral("too many entries"));
    for (const ZipEntry &entry : entries) {
        if (!isSafeEntryName(entry.name))
            return setError(error, QStringLiteral("unsafe entry name: %1").arg(entry.name));
    }

    quint16 dosTime = 0;
    quint16 dosDate = 0;
    dosDateTime(&dosTime, &dosDate);

    QByteArray out;
    struct CentralEntry {
        QString name;
        quint32 crc = 0;
        quint32 size = 0;
        quint32 offset = 0;
    };
    QVector<CentralEntry> central;
    central.reserve(entries.size());

    for (const ZipEntry &entry : entries) {
        const QByteArray nameUtf8 = entry.name.toUtf8();
        const quint32 crc = zipCrc32(entry.data);
        const quint32 size = quint32(entry.data.size());
        CentralEntry info;
        info.name = entry.name;
        info.crc = crc;
        info.size = size;
        info.offset = quint32(out.size());
        central.append(info);

        appendU32(out, kLocalHeaderSig);
        appendU16(out, kVersion);
        appendU16(out, kUtf8Flag);
        appendU16(out, 0); // method: stored
        appendU16(out, dosTime);
        appendU16(out, dosDate);
        appendU32(out, crc);
        appendU32(out, size); // compressed == stored size
        appendU32(out, size);
        appendU16(out, quint16(nameUtf8.size()));
        appendU16(out, 0); // extra length
        out.append(nameUtf8);
        out.append(entry.data);
    }

    const int centralStart = out.size();
    for (const CentralEntry &info : central) {
        const QByteArray nameUtf8 = info.name.toUtf8();
        appendU32(out, kCentralHeaderSig);
        appendU16(out, kVersion); // made by
        appendU16(out, kVersion); // needed
        appendU16(out, kUtf8Flag);
        appendU16(out, 0);
        appendU16(out, dosTime);
        appendU16(out, dosDate);
        appendU32(out, info.crc);
        appendU32(out, info.size);
        appendU32(out, info.size);
        appendU16(out, quint16(nameUtf8.size()));
        appendU16(out, 0); // extra
        appendU16(out, 0); // comment
        appendU16(out, 0); // disk
        appendU16(out, 0); // internal attrs
        appendU32(out, 0); // external attrs
        appendU32(out, info.offset);
        out.append(nameUtf8);
    }
    const int centralSize = out.size() - centralStart;

    appendU32(out, kEndRecordSig);
    appendU16(out, 0); // disk
    appendU16(out, 0); // central disk
    appendU16(out, quint16(entries.size()));
    appendU16(out, quint16(entries.size()));
    appendU32(out, quint32(centralSize));
    appendU32(out, quint32(centralStart));
    appendU16(out, 0); // comment length

    *outZip = out;
    return true;
}

bool readStoredZip(const QByteArray &zip, QVector<ZipEntry> *outEntries, QString *error)
{
    if (!outEntries)
        return setError(error, QStringLiteral("internal error: null output"));
    outEntries->clear();

    // Locate the End of Central Directory record (scan from the tail).
    const int kMinEndSize = 22;
    const int kMaxSearch = 22 + 65536;
    int endOffset = -1;
    for (int i = zip.size() - kMinEndSize; i >= 0 && i >= zip.size() - kMaxSearch; --i) {
        if (readU32(zip, i) == kEndRecordSig) {
            endOffset = i;
            break;
        }
    }
    if (endOffset < 0)
        return setError(error, QStringLiteral("not a ZIP archive"));
    if (readU16(zip, endOffset + 4) != 0 || readU16(zip, endOffset + 6) != 0)
        return setError(error, QStringLiteral("multi-disk archives are not supported"));
    const int entryCount = readU16(zip, endOffset + 10);
    const quint32 centralSize = readU32(zip, endOffset + 12);
    const quint32 centralOffset = readU32(zip, endOffset + 16);
    if (centralOffset + centralSize > quint32(zip.size()))
        return setError(error, QStringLiteral("corrupt central directory"));

    int cursor = int(centralOffset);
    for (int i = 0; i < entryCount; ++i) {
        if (cursor + 46 > zip.size() || readU32(zip, cursor) != kCentralHeaderSig)
            return setError(error, QStringLiteral("corrupt central directory entry"));
        const quint16 flags = readU16(zip, cursor + 8);
        const quint16 method = readU16(zip, cursor + 10);
        const quint32 crc = readU32(zip, cursor + 16);
        const quint32 compressedSize = readU32(zip, cursor + 20);
        const quint32 uncompressedSize = readU32(zip, cursor + 24);
        const int nameLength = readU16(zip, cursor + 28);
        const int extraLength = readU16(zip, cursor + 30);
        const int commentLength = readU16(zip, cursor + 32);
        const quint32 localOffset = readU32(zip, cursor + 42);
        const QString name = QString::fromUtf8(zip.mid(cursor + 46, nameLength));

        if ((flags & 0x1) != 0)
            return setError(error, QStringLiteral("encrypted entries are not supported"));
        if (method != 0 || compressedSize != uncompressedSize)
            return setError(error, QStringLiteral("unsupported compression method"));
        if (!isSafeEntryName(name))
            return setError(error, QStringLiteral("unsafe entry name: %1").arg(name));

        // Local header: skip its variable-length name/extra to the data.
        if (localOffset + 30 > quint32(zip.size()) || readU32(zip, int(localOffset)) != kLocalHeaderSig)
            return setError(error, QStringLiteral("corrupt local header"));
        const int localNameLength = readU16(zip, int(localOffset) + 26);
        const int localExtraLength = readU16(zip, int(localOffset) + 28);
        const int dataStart = int(localOffset) + 30 + localNameLength + localExtraLength;
        if (dataStart < 0 || dataStart + int(uncompressedSize) > zip.size())
            return setError(error, QStringLiteral("truncated entry data"));
        const QByteArray data = zip.mid(dataStart, int(uncompressedSize));
        if (zipCrc32(data) != crc)
            return setError(error, QStringLiteral("CRC mismatch for %1").arg(name));

        outEntries->append({name, data});
        cursor += 46 + nameLength + extraLength + commentLength;
    }
    return true;
}

} // namespace moodify
