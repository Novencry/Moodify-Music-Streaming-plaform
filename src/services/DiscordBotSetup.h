#pragma once

#include <QList>
#include <QPair>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace moodify {

// File-level helpers for setting up the self-hosted Discord bot (bot/) from
// Settings. The Discord bot token is kept DPAPI-protected in
// bot/data/bot-token.protected, handed to the bot as DISCORD_BOT_TOKEN when
// Moodify starts it, and never written to bot/.env, QSettings, logs, or the
// binary.
namespace DiscordBotSetup {

// Connect (1 << 20) + Speak (1 << 21): all the bot needs in voice.
// View Channel, Send Messages, Embed Links (now-playing messages), Connect, Speak.
constexpr qint64 kInvitePermissions = (qint64(1) << 10) | (qint64(1) << 11) | (qint64(1) << 14)
                                      | (qint64(1) << 20) | (qint64(1) << 21);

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
// `envText` without any KEY line.
QString withoutEnvKey(const QString &envText, const QString &key);

// The application id a bot token belongs to (its first, base64 segment),
// or empty when the token does not have that shape.
QString applicationIdFromToken(const QString &token);

bool storeBotToken(const QString &botDir, const QString &token, QString *error);
QString storedBotToken(const QString &botDir);
bool hasBotToken(const QString &botDir);
// Moves a DISCORD_BOT_TOKEN line out of bot/.env into the protected file.
// Returns true when a token was moved and the line removed.
bool moveEnvTokenToStore(const QString &botDir, QString *error);
// The environment to start the bot with: the system one plus the stored token.
QProcessEnvironment botProcessEnvironment(const QString &botDir);

// The bot folder next to this build (repo checkout layouts), or empty.
QString findBotDir(const QString &appDir);
// The bot folder chosen in Settings, else the one found next to this build.
QString configuredBotDir();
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
