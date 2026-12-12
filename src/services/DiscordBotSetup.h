#pragma once

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace moodify {

// File-level helpers for setting up the self-hosted Discord bot (bot/) from
// Settings. The Discord bot token passes through here only on its way into
// bot/.env; it is never kept in QSettings, logged or compiled in.
namespace DiscordBotSetup {

// Connect (1 << 20) + Speak (1 << 21): all the bot needs in voice.
constexpr qint64 kInvitePermissions = (qint64(1) << 20) | (qint64(1) << 21);

QString developerPortalUrl();
QString nodeDownloadUrl();
bool isValidApplicationId(const QString &applicationId);
bool isValidGuildId(const QString &guildId);
// OAuth2 invite link with scope "bot" and only Connect + Speak; empty for
// an invalid id.
QString inviteUrl(const QString &applicationId);

// `envText` with each KEY=value set: an existing KEY line is replaced in
// place, a missing one appended; every other line is kept. Values are
// stripped of line breaks.
QString withEnvValues(const QString &envText, const QList<QPair<QString, QString>> &values);
QString envValue(const QString &envText, const QString &key);

// The bot folder next to this build (repo checkout layouts), or empty.
QString findBotDir(const QString &appDir);
bool isBotDir(const QString &dir);
QString envFilePath(const QString &botDir);
QString startScriptPath(const QString &botDir);

// Reads bot/.env (or .env.example as the template), applies `values` and
// writes bot/.env atomically. Returns false with *error set on failure.
bool writeEnv(const QString &botDir, const QList<QPair<QString, QString>> &values, QString *error);
QStringList allowedGuildIds(const QString &botDir);

// The live single-use pairing code the bot mirrors into data/pairing-code,
// or empty if there is none (expired, used, or the bot is elsewhere).
QString readPairingCode(const QString &botDir);

} // namespace DiscordBotSetup
} // namespace moodify
