#include "BackupService.h"

#include "LocalLibrary.h"
#include "PlayHistoryStore.h"
#include "PlaybackSessionStore.h"
#include "UserProfile.h"
#include "ZipArchive.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>

namespace moodify {
namespace {

BackupResult failure(const QString &error)
{
    return {false, error};
}

QByteArray readFileBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

// Consistent snapshot of the live SQLite library via VACUUM INTO, so a
// backup never copies a half-written WAL pair.
bool vacuumDatabaseCopy(const QString &sourcePath, const QString &destPath, QString *error)
{
    const QString connection = QStringLiteral("moodify-backup-%1")
                                   .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(sourcePath);
    if (!database.open()) {
        *error = QStringLiteral("Could not open library database: %1")
                     .arg(database.lastError().text());
        QSqlDatabase::removeDatabase(connection);
        return false;
    }
    bool ok = false;
    {
        QSqlQuery query(database);
        // VACUUM INTO takes a filename literal; single quotes are doubled.
        query.prepare(QStringLiteral("VACUUM INTO '%1'")
                          .arg(QString(destPath).replace(QLatin1Char('\''), QStringLiteral("''"))));
        ok = query.exec();
        if (!ok)
            *error = QStringLiteral("Database snapshot failed: %1").arg(query.lastError().text());
    }
    database.close();
    QSqlDatabase::removeDatabase(connection);
    return ok;
}

QByteArray exportSettingsJson()
{
    QSettings settings;
    QJsonObject root;
    for (const QString &key : settings.allKeys()) {
        const QVariant value = settings.value(key);
        const QJsonValue jsonValue = QJsonValue::fromVariant(value);
        if (!jsonValue.isUndefined())
            root.insert(key, jsonValue);
    }
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool moveFile(const QString &from, const QString &to)
{
    QDir().mkpath(QFileInfo(to).absolutePath());
    QFile::remove(to);
    if (QFile::rename(from, to))
        return true;
    // Cross-device or destination quirks: fall back to copy + remove.
    if (QFile::copy(from, to)) {
        QFile::remove(from);
        return true;
    }
    return false;
}

} // namespace

QString BackupService::pendingRestoreDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/restore-pending");
}

BackupResult BackupService::exportTo(const QString &zipPath, LocalLibrary &library,
                                     UserProfile &profile)
{
    QTemporaryDir staging;
    if (!staging.isValid())
        return failure(QStringLiteral("Could not create a temporary staging directory"));

    QVector<ZipEntry> entries;
    QString error;
    const QString dbSnapshot = staging.path() + QStringLiteral("/moodify.db");
    if (!vacuumDatabaseCopy(library.databasePath(), dbSnapshot, &error))
        return failure(error);
    entries.append({QStringLiteral("moodify.db"), readFileBytes(dbSnapshot)});

    const auto appendIfExists = [&entries](const QString &path, const QString &entryName) {
        if (!path.isEmpty() && QFile::exists(path))
            entries.append({entryName, readFileBytes(path)});
    };
    appendIfExists(profile.profilePath(), QStringLiteral("profile.json"));
    if (!profile.avatarPath().isEmpty()) {
        const QString suffix = QFileInfo(profile.avatarPath()).suffix();
        appendIfExists(profile.avatarPath(),
                       QStringLiteral("avatar") + (suffix.isEmpty() ? QString() : QLatin1Char('.') + suffix));
    }
    appendIfExists(defaultPlayHistoryPath(), QStringLiteral("play-history.json"));
    appendIfExists(defaultPlaybackSessionPath(), QStringLiteral("playback-session.json"));
    entries.append({QStringLiteral("settings.json"), exportSettingsJson()});

    QJsonObject manifest;
    manifest.insert(QStringLiteral("format"), QStringLiteral("moodify-backup"));
    manifest.insert(QStringLiteral("version"), 1);
    manifest.insert(QStringLiteral("createdSecs"), QDateTime::currentDateTime().toSecsSinceEpoch());
#ifdef MOODIFY_VERSION
    manifest.insert(QStringLiteral("appVersion"), QString::fromLatin1(MOODIFY_VERSION));
#endif
    QJsonArray files;
    for (const ZipEntry &entry : entries) {
        QJsonObject fileInfo;
        fileInfo.insert(QStringLiteral("name"), entry.name);
        fileInfo.insert(QStringLiteral("sha256"), sha256Hex(entry.data));
        files.append(fileInfo);
    }
    manifest.insert(QStringLiteral("files"), files);
    entries.append({QStringLiteral("manifest.json"),
                    QJsonDocument(manifest).toJson(QJsonDocument::Compact)});

    QByteArray zipBytes;
    if (!writeStoredZip(entries, &zipBytes, &error))
        return failure(error);
    QSaveFile file(zipPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(zipBytes) != zipBytes.size()
        || !file.commit())
        return failure(QStringLiteral("Could not write %1").arg(zipPath));
    return {true, {}};
}

BackupResult BackupService::stageRestore(const QString &zipPath)
{
    const QByteArray zipBytes = readFileBytes(zipPath);
    if (zipBytes.isEmpty())
        return failure(QStringLiteral("Could not read %1").arg(zipPath));

    QVector<ZipEntry> entries;
    QString error;
    if (!readStoredZip(zipBytes, &entries, &error))
        return failure(error);

    const ZipEntry *manifestEntry = nullptr;
    for (const ZipEntry &entry : entries) {
        if (entry.name == QLatin1String("manifest.json"))
            manifestEntry = &entry;
    }
    if (!manifestEntry)
        return failure(QStringLiteral("Not a Moodify backup (no manifest.json)"));
    const QJsonObject manifest = QJsonDocument::fromJson(manifestEntry->data).object();
    if (manifest.value(QStringLiteral("format")).toString() != QLatin1String("moodify-backup"))
        return failure(QStringLiteral("Not a Moodify backup (bad manifest)"));
    if (manifest.value(QStringLiteral("version")).toInt() != 1)
        return failure(QStringLiteral("Unsupported backup version"));

    // Verify every manifest file hash before staging a single byte.
    for (const QJsonValue &fileValue : manifest.value(QStringLiteral("files")).toArray()) {
        const QJsonObject fileInfo = fileValue.toObject();
        const QString name = fileInfo.value(QStringLiteral("name")).toString();
        const QString expected = fileInfo.value(QStringLiteral("sha256")).toString();
        const ZipEntry *found = nullptr;
        for (const ZipEntry &entry : entries) {
            if (entry.name == name)
                found = &entry;
        }
        if (!found)
            return failure(QStringLiteral("Backup is missing %1").arg(name));
        if (!expected.isEmpty() && sha256Hex(found->data) != expected) {
            return failure(QStringLiteral("Checksum mismatch for %1 — backup is corrupt").arg(name));
        }
    }

    const QString dir = pendingRestoreDirectory();
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    for (const ZipEntry &entry : entries) {
        if (entry.name == QLatin1String("manifest.json"))
            continue;
        const QString target = dir + QLatin1Char('/') + entry.name;
        QDir().mkpath(QFileInfo(target).absolutePath());
        QSaveFile file(target);
        if (!file.open(QIODevice::WriteOnly) || file.write(entry.data) != entry.data.size()
            || !file.commit())
            return failure(QStringLiteral("Could not stage %1").arg(entry.name));
    }
    QSaveFile marker(dir + QStringLiteral("/pending.json"));
    if (marker.open(QIODevice::WriteOnly)) {
        QJsonObject pending;
        pending.insert(QStringLiteral("stagedSecs"),
                       QDateTime::currentDateTime().toSecsSinceEpoch());
        marker.write(QJsonDocument(pending).toJson(QJsonDocument::Compact));
        marker.commit();
    }
    return {true, {}};
}

bool BackupService::applyPendingRestoreIfAny()
{
    const QString dir = pendingRestoreDirectory();
    const QString marker = dir + QStringLiteral("/pending.json");
    if (!QFile::exists(marker))
        return false;

    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appData.isEmpty())
        return false;
    QDir().mkpath(appData);

    const auto moveIfStaged = [&dir](const QString &entryName, const QString &targetPath) {
        const QString staged = dir + QLatin1Char('/') + entryName;
        if (QFile::exists(staged))
            moveFile(staged, targetPath);
    };

    // A stale WAL/shm must not pair with the restored database file.
    const QString dbTarget = appData + QStringLiteral("/moodify.db");
    moveIfStaged(QStringLiteral("moodify.db"), dbTarget);
    QFile::remove(dbTarget + QStringLiteral("-wal"));
    QFile::remove(dbTarget + QStringLiteral("-shm"));
    moveIfStaged(QStringLiteral("profile.json"),
                 appData + QStringLiteral("/profile.json"));
    moveIfStaged(QStringLiteral("play-history.json"), defaultPlayHistoryPath());
    moveIfStaged(QStringLiteral("playback-session.json"), defaultPlaybackSessionPath());

    // Avatar entry keeps its original suffix (avatar.png/.jpg/...).
    const QStringList stagedFiles = QDir(dir).entryList(QDir::Files);
    for (const QString &name : stagedFiles) {
        if (name.startsWith(QLatin1String("avatar.")))
            moveIfStaged(name, appData + QLatin1Char('/') + name);
    }

    const QString settingsPath = dir + QStringLiteral("/settings.json");
    if (QFile::exists(settingsPath)) {
        const QJsonObject settings =
            QJsonDocument::fromJson(readFileBytes(settingsPath)).object();
        QSettings target;
        for (auto it = settings.constBegin(); it != settings.constEnd(); ++it)
            target.setValue(it.key(), it.value().toVariant());
        target.sync();
    }

    QDir(dir).removeRecursively();
    return true;
}

} // namespace moodify
