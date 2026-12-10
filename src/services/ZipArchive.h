#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace moodify {

// Minimal ZIP archive support (stored / no compression) for backup
// bundles: enough of APPNOTE to write archives any unzip can read and
// to read back what we wrote — with CRC32 verification and path
// traversal rejection on read. No compression keeps this dependency-free
// (Qt has no zip writer in its core modules).
struct ZipEntry {
    QString name; // relative path inside the archive, '/' separators
    QByteArray data;
};

quint32 zipCrc32(const QByteArray &data);

// Writes `entries` as a stored-method ZIP. Entry names must be relative
// and free of ".." segments. Returns false (with `error`) on bad names.
bool writeStoredZip(const QVector<ZipEntry> &entries, QByteArray *outZip,
                    QString *error = nullptr);

// Reads a stored-method ZIP, verifying every entry's CRC32. Compression
// methods, encryption, and multi-disk archives are rejected.
bool readStoredZip(const QByteArray &zip, QVector<ZipEntry> *outEntries,
                   QString *error = nullptr);

} // namespace moodify
