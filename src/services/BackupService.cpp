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
        if (BackupService::isSensitiveSettingsKey(key))
            continue;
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
    if (QFile::rename(from, to))
        return true;
    if (QFile::copy(from, to)) {
        QFile::remove(from);
        return true;
    }
    QFile::remove(to);
    return false;
}

struct RestoreMove {
    QString staged;
    QString target;
    QString aside;
    bool movedAside = false;
    bool placed = false;
};

QString asidePath(const QString &target)
{
    return target + QStringLiteral(".pre-restore");
}

void rollbackRestore(QVector<RestoreMove> &moves)
{
    for (int i = moves.size() - 1; i >= 0; --i) {
        RestoreMove &move = moves[i];
        // Back into staging, not deleted: the restore is retried on the
        // next launch and must still find every staged file.
        if (move.placed && !moveFile(move.target, move.staged))
            QFile::remove(move.target);
        if (move.movedAside)
            QFile::rename(move.aside, move.target);
    }
}

bool performRestoreMoves(QVector<RestoreMove> &moves)
{
    for (RestoreMove &move : moves) {
        move.aside = asidePath(move.target);
        QFile::remove(move.aside);
        if (QFile::exists(move.target)) {
            if (!QFile::rename(move.target, move.aside)) {
                rollbackRestore(moves);
                return false;
            }
            move.movedAside = true;
        }
        if (move.staged.isEmpty())
            continue;
        if (!moveFile(move.staged, move.target)) {
            rollbackRestore(moves);
            return false;
        }
        move.placed = true;
    }
    return true;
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
            return failure(QStringLiteral("This backup is damaged (%1 does not match its checksum)").arg(name));
        }
    }

    const QString dir = pendingRestoreDirectory();
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    const QString stagingRoot = QDir::cleanPath(QFileInfo(dir).absoluteFilePath());
    for (const ZipEntry &entry : entries) {
        if (entry.name == QLatin1String("manifest.json"))
            continue;
        const QString target = QDir::cleanPath(
            QFileInfo(dir + QLatin1Char('/') + entry.name).absoluteFilePath());
        if (!target.startsWith(stagingRoot + QLatin1Char('/'))) {
            QDir(dir).removeRecursively();
            return failure(QStringLiteral("Unsafe path in backup: %1").arg(entry.name));
        }
        QDir().mkpath(QFileInfo(target).absolutePath());
        QSaveFile file(target);
        if (!file.open(QIODevice::WriteOnly) || file.write(entry.data) != entry.data.size()
            || !file.commit()) {
            QDir(dir).removeRecursively();
            return failure(QStringLiteral("Could not stage %1").arg(entry.name));
        }
    }
    QJsonObject pending;
    pending.insert(QStringLiteral("stagedSecs"), QDateTime::currentDateTime().toSecsSinceEpoch());
    const QByteArray pendingBytes = QJsonDocument(pending).toJson(QJsonDocument::Compact);
    QSaveFile marker(dir + QStringLiteral("/pending.json"));
    if (!marker.open(QIODevice::WriteOnly) || marker.write(pendingBytes) != pendingBytes.size()
        || !marker.commit()) {
        QDir(dir).removeRecursively();
        return failure(QStringLiteral("Could not write the restore marker"));
    }
    return {true, {}};
}

bool BackupService::isDestinationSettingsKey(const QString &key)
{
    static const QStringList markers = {
        QStringLiteral("endpoint"), QStringLiteral("url"),    QStringLiteral("address"),
        QStringLiteral("server"),   QStringLiteral("host"),   QStringLiteral("dir"),
        QStringLiteral("folder"),   QStringLiteral("path"),
    };
    const QString lower = key.toLower();
    for (const QString &marker : markers) {
        if (lower.contains(marker))
            return true;
    }
    return false;
}

bool BackupService::isSensitiveSettingsKey(const QString &key)
{
    static const QStringList markers = {
        QStringLiteral("token"),  QStringLiteral("secret"),   QStringLiteral("apikey"),
        QStringLiteral("api_key"), QStringLiteral("password"),
    };
    const QString lowered = key.toLower();
    for (const QString &marker : markers) {
        if (lowered.contains(marker))
            return true;
    }
    return false;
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

    QVector<RestoreMove> moves;
    const auto addIfStaged = [&moves, &dir](const QString &entryName, const QString &targetPath) {
        const QString staged = dir + QLatin1Char('/') + entryName;
        if (QFile::exists(staged))
            moves.append({staged, targetPath, {}, false, false});
    };

    const QString dbTarget = appData + QStringLiteral("/moodify.db");
    addIfStaged(QStringLiteral("moodify.db"), dbTarget);
    if (!moves.isEmpty()) {
        // A stale WAL/shm must not pair with the restored database file.
        moves.append({{}, dbTarget + QStringLiteral("-wal"), {}, false, false});
        moves.append({{}, dbTarget + QStringLiteral("-shm"), {}, false, false});
    }
    addIfStaged(QStringLiteral("profile.json"), appData + QStringLiteral("/profile.json"));
    addIfStaged(QStringLiteral("play-history.json"), defaultPlayHistoryPath());
    addIfStaged(QStringLiteral("playback-session.json"), defaultPlaybackSessionPath());

    // Avatar entry keeps its original suffix (avatar.png/.jpg/...).
    const QStringList stagedFiles = QDir(dir).entryList(QDir::Files);
    for (const QString &name : stagedFiles) {
        if (name.startsWith(QLatin1String("avatar.")))
            addIfStaged(name, appData + QLatin1Char('/') + name);
    }

    if (!performRestoreMoves(moves))
        return false;

    const QString settingsPath = dir + QStringLiteral("/settings.json");
    if (QFile::exists(settingsPath)) {
        const QJsonObject settings =
            QJsonDocument::fromJson(readFileBytes(settingsPath)).object();
        QSettings target;
        for (auto it = settings.constBegin(); it != settings.constEnd(); ++it) {
            if (!isSensitiveSettingsKey(it.key()) && !isDestinationSettingsKey(it.key()))
                target.setValue(it.key(), it.value().toVariant());
        }
        target.sync();
    }

    for (const RestoreMove &move : moves) {
        if (move.movedAside)
            QFile::remove(move.aside);
    }
    QDir(dir).removeRecursively();
    return true;
}

} // namespace moodify
