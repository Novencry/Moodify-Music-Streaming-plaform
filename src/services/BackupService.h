#pragma once

#include <QString>

namespace moodify {

class LocalLibrary;
class UserProfile;

struct BackupResult {
    bool ok = false;
    QString error;
};

// Local-first backup/restore bundle: one ZIP (stored entries) holding
// the library database (VACUUM snapshot), profile + avatar, play
// history/session files, and exported QSettings — plus a manifest.json
// with per-file SHA-256s verified on restore. Restore is staged: the
// verified files land in a pending directory and are moved into place
// by applyPendingRestoreIfAny() at the next app start, before any
// singleton opens the live database.
class BackupService
{
public:
    static BackupResult exportTo(const QString &zipPath, LocalLibrary &library,
                                 UserProfile &profile);
    static BackupResult stageRestore(const QString &zipPath);
    static bool applyPendingRestoreIfAny();
    static QString pendingRestoreDirectory();
    static bool isSensitiveSettingsKey(const QString &key);
    // Where data is sent (endpoints, servers) or machine-specific folders:
    // never taken from a backup, which may come from someone else.
    static bool isDestinationSettingsKey(const QString &key);
};

} // namespace moodify
