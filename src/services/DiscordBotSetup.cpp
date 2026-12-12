#include "DiscordBotSetup.h"

#include "BotInstaller.h"
#include "SecureTokenStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QUrlQuery>

#include <functional>

namespace moodify::DiscordBotSetup {
namespace {
const QRegularExpression &snowflake()
{
    static const QRegularExpression pattern(QStringLiteral("^\\d{17,20}$"));
    return pattern;
}

QString keyOf(const QString &line)
{
    const QString trimmed = line.trimmed();
    if (trimmed.startsWith(QLatin1Char('#')))
        return {};
    const int eq = trimmed.indexOf(QLatin1Char('='));
    return eq > 0 ? trimmed.left(eq).trimmed() : QString();
}

QString readText(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}
} // namespace

QString developerPortalUrl()
{
    return QStringLiteral("https://discord.com/developers/applications");
}

QString nodeDownloadUrl()
{
    return QStringLiteral("https://nodejs.org/en/download");
}

bool isValidApplicationId(const QString &applicationId)
{
    return snowflake().match(applicationId.trimmed()).hasMatch();
}

bool isValidGuildId(const QString &guildId)
{
    return snowflake().match(guildId).hasMatch();
}

QString inviteUrl(const QString &applicationId)
{
    if (!isValidApplicationId(applicationId))
        return {};
    QUrl url(QStringLiteral("https://discord.com/oauth2/authorize"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("client_id"), applicationId.trimmed());
    query.addQueryItem(QStringLiteral("scope"), QStringLiteral("bot"));
    query.addQueryItem(QStringLiteral("permissions"), QString::number(kInvitePermissions));
    url.setQuery(query);
    return url.toString(QUrl::FullyEncoded);
}

QString withEnvValues(const QString &envText, const QList<QPair<QString, QString>> &values)
{
    QStringList lines = envText.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();
    for (QString &line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
    }
    for (const auto &[key, rawValue] : values) {
        QString value = rawValue;
        value.remove(QLatin1Char('\r'));
        value.remove(QLatin1Char('\n'));
        const QString entry = key + QLatin1Char('=') + value.trimmed();
        bool replaced = false;
        for (QString &line : lines) {
            if (keyOf(line) == key) {
                line = entry;
                replaced = true;
                break;
            }
        }
        if (!replaced)
            lines.append(entry);
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString envValue(const QString &envText, const QString &key)
{
    for (const QString &line : envText.split(QLatin1Char('\n'))) {
        if (keyOf(line) != key)
            continue;
        return line.mid(line.indexOf(QLatin1Char('=')) + 1).trimmed();
    }
    return {};
}

bool isBotDir(const QString &dir)
{
    return !dir.isEmpty() && QFileInfo::exists(QDir(dir).filePath(QStringLiteral("src/index.js")))
           && QFileInfo::exists(QDir(dir).filePath(QStringLiteral("package.json")));
}

QString findBotDir(const QString &appDir)
{
    const QDir base(appDir);
    for (const QString &relative : {QStringLiteral("bot"), QStringLiteral("../bot"), QStringLiteral("../../bot")}) {
        const QString candidate = QDir::cleanPath(base.filePath(relative));
        if (isBotDir(candidate))
            return QDir::toNativeSeparators(candidate);
    }
    return {};
}

QString configuredBotDir()
{
    // Settings choice, then a repo checkout next to this build (dev), then
    // the copy installed from Settings > Install bot.
    const QString chosen = QSettings().value(QStringLiteral("moodify/discordBot/folder")).toString();
    if (isBotDir(chosen))
        return chosen;
    const QString checkout = findBotDir(QCoreApplication::applicationDirPath());
    if (!checkout.isEmpty())
        return checkout;
    const QString installed = BotInstaller::botDir();
    return isBotDir(installed) ? QDir::toNativeSeparators(installed) : QString();
}

QString envFilePath(const QString &botDir)
{
    return QDir(botDir).filePath(QStringLiteral(".env"));
}

QString startScriptPath(const QString &botDir)
{
    return QDir::cleanPath(QDir(botDir).filePath(QStringLiteral("../scripts/bot.ps1")));
}

static bool rewriteEnv(const QString &botDir, const std::function<QString(const QString &)> &change,
                       QString *error)
{
    if (!isBotDir(botDir)) {
        if (error)
            *error = QStringLiteral("That folder does not contain the Moodify bot.");
        return false;
    }
    // Start from the template only when there is no .env yet. An existing
    // file that cannot be read (antivirus scan, editor lock) must not be
    // replaced by the template, which would erase the bot token.
    const QString envPath = envFilePath(botDir);
    QString text;
    if (QFileInfo::exists(envPath)) {
        QFile existing(envPath);
        if (!existing.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QCoreApplication::translate("DiscordBotSetup",
                                                     "Could not read %1 (%2). Close any program using it and try again.")
                             .arg(QDir::toNativeSeparators(envPath), existing.errorString());
            return false;
        }
        text = QString::fromUtf8(existing.readAll());
    } else {
        text = readText(QDir(botDir).filePath(QStringLiteral(".env.example")));
    }

    QSaveFile file(envFilePath(botDir));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.write(change(text).toUtf8());
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    // It held the bot token before Moodify kept it, and may still for
    // hand-run or Docker bots: owner-only where the OS supports it.
    QFile::setPermissions(envPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool writeEnv(const QString &botDir, const QList<QPair<QString, QString>> &values, QString *error)
{
    return rewriteEnv(botDir, [&values](const QString &text) { return withEnvValues(text, values); }, error);
}

QString withoutEnvKey(const QString &envText, const QString &key)
{
    QStringList kept;
    for (QString line : envText.split(QLatin1Char('\n'))) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (keyOf(line) != key)
            kept << line;
    }
    while (!kept.isEmpty() && kept.last().isEmpty())
        kept.removeLast();
    return kept.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString applicationIdFromToken(const QString &token)
{
    // A bot token is "<base64 bot user id>.<timestamp>.<hmac>"; for bot
    // applications the bot user id is the application id.
    const QByteArray first = token.trimmed().section(QLatin1Char('.'), 0, 0).toLatin1();
    if (first.isEmpty())
        return {};
    for (const auto options : {QByteArray::Base64Encoding, QByteArray::Base64UrlEncoding}) {
        const auto decoded = QByteArray::fromBase64Encoding(
            first, options | QByteArray::AbortOnBase64DecodingErrors);
        const QString id = QString::fromLatin1(decoded.decoded);
        if (decoded && isValidApplicationId(id))
            return id;
    }
    return {};
}

namespace {
constexpr const char *kTokenEnvKey = "DISCORD_BOT_TOKEN";

// Beside the bot rather than in a Moodify profile: every profile that uses
// this bot folder (the real one and the "test" one) starts the same bot.
QString tokenFilePath(const QString &botDir)
{
    return QDir(botDir).filePath(QStringLiteral("data/bot-token.protected"));
}
} // namespace

bool storeBotToken(const QString &botDir, const QString &token, QString *error)
{
    QDir().mkpath(QDir(botDir).filePath(QStringLiteral("data")));
    QSaveFile file(tokenFilePath(botDir));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.write(SecureTokenStore::protect(token.trimmed()).toUtf8());
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    QFile::setPermissions(tokenFilePath(botDir), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QString storedBotToken(const QString &botDir)
{
    bool ok = false;
    const QString token = SecureTokenStore::unprotect(readText(tokenFilePath(botDir)).trimmed(), &ok);
    return ok ? token : QString();
}

bool hasBotToken(const QString &botDir)
{
    return !storedBotToken(botDir).isEmpty();
}

bool moveEnvTokenToStore(const QString &botDir, QString *error)
{
    if (!isBotDir(botDir))
        return false;
    const QString key = QString::fromLatin1(kTokenEnvKey);
    const QString envToken = envValue(readText(envFilePath(botDir)), key);
    if (envToken.isEmpty())
        return false;
    if (!storeBotToken(botDir, envToken, error))
        return false;
    return rewriteEnv(botDir, [&key](const QString &text) { return withoutEnvKey(text, key); }, error);
}

QProcessEnvironment botProcessEnvironment(const QString &botDir)
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const QString token = storedBotToken(botDir);
    if (!token.isEmpty())
        environment.insert(QString::fromLatin1(kTokenEnvKey), token);
    // scripts/bot.ps1 runs the bot with Moodify's private Node when present.
    const QString node = BotInstaller::privateNodeExecutable();
    if (!node.isEmpty()) {
        environment.insert(QStringLiteral("MOODIFY_NODE"), QDir::toNativeSeparators(node));
        environment.insert(QStringLiteral("PATH"), QDir::toNativeSeparators(QFileInfo(node).absolutePath())
                                                       + QLatin1Char(';') + environment.value(QStringLiteral("PATH")));
    }
    return environment;
}

QStringList allowedGuildIds(const QString &botDir)
{
    QStringList ids;
    const QString raw = envValue(readText(envFilePath(botDir)), QStringLiteral("ALLOWED_GUILD_IDS"));
    for (const QString &part : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString id = part.trimmed();
        if (isValidGuildId(id))
            ids.append(id);
    }
    return ids;
}

QString readPairingCode(const QString &botDir)
{
    const QString first = readText(QDir(botDir).filePath(QStringLiteral("data/pairing-code")))
                              .section(QLatin1Char('\n'), 0, 0)
                              .trimmed();
    static const QRegularExpression sixDigits(QStringLiteral("^\\d{6}$"));
    return sixDigits.match(first).hasMatch() ? first : QString();
}

} // namespace moodify::DiscordBotSetup
