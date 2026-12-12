#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <functional>

class QNetworkAccessManager;

namespace moodify {

// Installs the Discord bot that ships inside Moodify.exe on demand
// (docs/DISCORD_BOT_INSTALL_PLAN.md, D1 to D7): unpacks the embedded bundle
// to %LOCALAPPDATA%\Moodify\bot, downloads a private Node.js (pinned
// version, SHA-256 checked) to %LOCALAPPDATA%\Moodify\node, runs npm ci with
// it, and points the bot at Moodify's yt-dlp and ffmpeg. Update replaces only
// the bot's own files; Remove deletes everything, the token included.
class BotInstaller : public QObject
{
    Q_OBJECT
public:
    struct NodeRelease {
        QString version;
        QString url;
        QByteArray sha256; // lowercase hex
        QString folder;    // top folder inside the zip
    };

    explicit BotInstaller(QObject *parent = nullptr);

    // %LOCALAPPDATA%\Moodify: shared by every Moodify profile on this account.
    static QString installRoot();
    static QString botDir(const QString &root = installRoot());
    static QString nodeDir(const QString &root = installRoot());
    // node.exe of the private Node, or empty when not installed.
    static QString privateNodeExecutable(const QString &root = installRoot());
    static QString embeddedVersion();
    // The bot version in `botDir`/package.json, or empty.
    static QString installedVersion(const QString &botDir);
    static bool isInstalled(const QString &root = installRoot());
    static bool updateAvailable(const QString &root = installRoot());
    static NodeRelease nodeRelease();

    // File steps, unit tested. Copies the embedded bundle under `root`
    // (bot/src, bot/package*.json, scripts/bot.ps1), keeping bot/.env and
    // bot/data. *lockChanged reports whether package-lock.json differed.
    static bool unpackBundle(const QString &root, QString *error, bool *lockChanged = nullptr);
    static bool sha256Matches(const QString &file, const QByteArray &expectedHex);
    // Deletes bot, scripts and node under `root`.
    static bool removeInstall(const QString &root, QString *error);

    bool isBusy() const { return m_busy; }
    void install();
    void update();
    void remove();

signals:
    void progress(const QString &text);
    void finished(bool ok, const QString &message);

private:
    void fail(const QString &message);
    void succeed(const QString &message);
    void ensureNode(const std::function<void()> &next);
    void runNpmCi(const std::function<void()> &next);
    void writeToolPaths();
    void stopRunningBot(const std::function<void()> &next);

    QNetworkAccessManager *m_net = nullptr;
    bool m_busy = false;
};

} // namespace moodify
