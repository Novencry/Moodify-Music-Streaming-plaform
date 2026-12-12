#include "DiscordBotSetup.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>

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

QString envFilePath(const QString &botDir)
{
    return QDir(botDir).filePath(QStringLiteral(".env"));
}

QString startScriptPath(const QString &botDir)
{
    return QDir::cleanPath(QDir(botDir).filePath(QStringLiteral("../scripts/bot.ps1")));
}

bool writeEnv(const QString &botDir, const QList<QPair<QString, QString>> &values, QString *error)
{
    if (!isBotDir(botDir)) {
        if (error)
            *error = QStringLiteral("That folder does not contain the Moodify bot.");
        return false;
    }
    QString text = readText(envFilePath(botDir));
    if (text.isEmpty())
        text = readText(QDir(botDir).filePath(QStringLiteral(".env.example")));

    QSaveFile file(envFilePath(botDir));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.write(withEnvValues(text, values).toUtf8());
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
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
