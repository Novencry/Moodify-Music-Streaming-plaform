#include "SettingsPage.h"

#include "AppContext.h"
#include "Backend.h"
#include "DiscordBotClient.h"
#include "DiscordBotSetup.h"
#include "BotInstaller.h"
#include "ModalDialog.h"
#include "MnemonicText.h"
#include "PlayerController.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <memory>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QPixmap>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QDebug>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QShowEvent>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>

using namespace moodify;

namespace {

const QString kFolderKey = QStringLiteral("moodify/discordBot/folder");
const QString kApplicationIdKey = QStringLiteral("moodify/discordBot/applicationId");

QPushButton *pillButton(const QString &text, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(QStringLiteral("OutlinePill"));
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

QLabel *mutedLabel(QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(QStringLiteral("MutedLabel"));
    label->setWordWrap(true);
    label->setTextFormat(Qt::RichText);
    label->setOpenExternalLinks(true);
    return label;
}

QWidget *column(QWidget *parent, QVBoxLayout **layout)
{
    auto *widget = new QWidget(parent);
    *layout = new QVBoxLayout(widget);
    (*layout)->setContentsMargins(0, 0, 0, 0);
    (*layout)->setSpacing(6);
    return widget;
}

QHBoxLayout *row(QVBoxLayout *parent)
{
    auto *layout = new QHBoxLayout;
    layout->setSpacing(8);
    parent->addLayout(layout);
    return layout;
}

bool isLoopbackAddress(const QString &address)
{
    const QString host = QUrl(address).host();
    return host == QLatin1String("localhost") || QHostAddress(host).isLoopback();
}

// Runs one helper process (npm, the start script) without blocking the UI.
void runProcess(QObject *owner, const QString &program, const QStringList &arguments,
                const QString &workingDir, std::function<void(bool ok, const QString &output)> done,
                const QProcessEnvironment &environment = {})
{
    auto *process = new QProcess(owner);
    process->setWorkingDirectory(workingDir);
    if (!environment.isEmpty())
        process->setProcessEnvironment(environment);
    process->setProcessChannelMode(QProcess::MergedChannels);
    QObject::connect(process, &QProcess::finished, owner, [process, done](int exitCode, QProcess::ExitStatus status) {
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        process->deleteLater();
        done(status == QProcess::NormalExit && exitCode == 0, output);
    });
    QObject::connect(process, &QProcess::errorOccurred, owner, [process, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        done(false, process->errorString());
    });
    process->start(program, arguments);
}

QString lastLine(const QString &output)
{
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last().trimmed().toHtmlEscaped();
}

} // namespace

void SettingsPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
    m_context.backend.discordBot()->checkStatus();
}

void SettingsPage::addDiscordBotSection(QWidget *columnWidget)
{
    DiscordBotClient *bot = m_context.backend.discordBot();
    addSection(tr("Discord voice bot"), true);

    // Bot folder: the Settings choice, a repo checkout next to the build, or
    // the copy installed below.
    auto *folderEdit = new QLineEdit(columnWidget);
    folderEdit->setText(DiscordBotSetup::configuredBotDir());
    folderEdit->setPlaceholderText(tr("Folder that contains the bot (bot\\src\\index.js)"));
    const auto botDir = [folderEdit] { return folderEdit->text().trimmed(); };

    // Install, update or remove the bot that ships inside Moodify.exe.
    if (BotInstaller *installer = m_context.backend.botInstaller()) {
        QVBoxLayout *layout = nullptr;
        QWidget *control = column(columnWidget, &layout);
        QHBoxLayout *buttons = row(layout);
        auto *installButton = pillButton(tr("Install bot"), control);
        auto *updateButton = pillButton(tr("Update bot"), control);
        auto *removeButton = pillButton(tr("Remove bot"), control);
        buttons->addWidget(installButton);
        buttons->addWidget(updateButton);
        buttons->addWidget(removeButton);
        buttons->addStretch(1);
        auto *installStatus = mutedLabel(control);
        installStatus->setTextFormat(Qt::PlainText);
        layout->addWidget(installStatus);

        const auto refreshInstall = [installer, installButton, updateButton, removeButton, installStatus] {
            const bool installed = BotInstaller::isInstalled();
            const bool busy = installer->isBusy();
            installButton->setVisible(!installed);
            updateButton->setVisible(installed && BotInstaller::updateAvailable());
            removeButton->setVisible(installed);
            for (QPushButton *button : {installButton, updateButton, removeButton})
                button->setEnabled(!busy);
            if (busy)
                return;
            installStatus->setText(
                !installed ? tr("Not installed. Install downloads Node.js (about 30 MB) and the bot's libraries "
                                "(about 26 MB) into your user folder; nothing is installed system-wide.")
                : BotInstaller::updateAvailable()
                    ? tr("Installed version %1. Version %2 is included in this Moodify.")
                          .arg(BotInstaller::installedVersion(BotInstaller::botDir()), BotInstaller::embeddedVersion())
                    : tr("Installed (version %1).").arg(BotInstaller::installedVersion(BotInstaller::botDir())));
        };
        refreshInstall();
        connect(installButton, &QPushButton::clicked, installer, &BotInstaller::install);
        connect(updateButton, &QPushButton::clicked, installer, &BotInstaller::update);
        connect(removeButton, &QPushButton::clicked, this, [this, installer] {
            if (ModalDialog::confirm(this, tr("Remove the Discord bot"),
                                     tr("Stop the bot and delete it, its saved token and its private Node.js "
                                        "from this PC? You can install it again later."),
                                     tr("Remove bot")))
                installer->remove();
        });
        connect(installer, &BotInstaller::progress, installStatus,
                [installStatus, refreshInstall](const QString &text) {
                    refreshInstall();
                    installStatus->setText(text);
                });
        connect(installer, &BotInstaller::finished, installStatus,
                [installStatus, refreshInstall, folderEdit](bool ok, const QString &message) {
                    refreshInstall();
                    folderEdit->setText(DiscordBotSetup::configuredBotDir());
                    if (!ok)
                        installStatus->setText(message);
                    else
                        emit PlayerController::instance()->noticeShown(message);
                });
        addRow(tr("Discord bot"),
               tr("The bot that plays Moodify in your Discord voice channel. It runs only while you play "
                  "something there."),
               control, QStringLiteral("discord bot install update remove node download"));
    }
    // A token saved by an earlier version lives in bot/.env: move it into the
    // encrypted store once (Start passes it to the bot from there).
    if (DiscordBotSetup::isBotDir(botDir())) {
        QString moveError;
        DiscordBotSetup::moveEnvTokenToStore(botDir(), &moveError);
        if (!moveError.isEmpty())
            qWarning() << "Discord bot: could not remove the token from bot/.env:" << moveError;
    }
    {
        QVBoxLayout *layout = nullptr;
        QWidget *control = column(columnWidget, &layout);
        QHBoxLayout *line = row(layout);
        folderEdit->setParent(control);
        folderEdit->setMinimumWidth(270);
        auto *browse = pillButton(tr("Browse..."), control);
        line->addWidget(folderEdit);
        line->addWidget(browse);
        line->addStretch(1);
        connect(folderEdit, &QLineEdit::editingFinished, this, [folderEdit] {
            QSettings().setValue(kFolderKey, folderEdit->text().trimmed());
        });
        connect(browse, &QPushButton::clicked, this, [this, folderEdit] {
            const QString dir = QFileDialog::getExistingDirectory(this, tr("Bot folder"), folderEdit->text());
            if (dir.isEmpty())
                return;
            folderEdit->setText(QDir::toNativeSeparators(dir));
            QSettings().setValue(kFolderKey, folderEdit->text());
        });
        addRow(tr("Bot folder"),
               tr("The bot runs on your PC or your own server, never on Moodify's side"),
               control, QStringLiteral("discord bot voice folder setup"));
    }

    // Step 1-3: Developer Portal, invite link, token into bot/.env.
    {
        QVBoxLayout *layout = nullptr;
        QWidget *control = column(columnWidget, &layout);

        QHBoxLayout *portalRow = row(layout);
        auto *portal = pillButton(tr("1. Open Developer Portal"), control);
        portalRow->addWidget(portal);
        portalRow->addStretch(1);

        QHBoxLayout *tokenRow = row(layout);
        auto *tokenEdit = new QLineEdit(control);
        tokenEdit->setMinimumWidth(200);
        tokenEdit->setEchoMode(QLineEdit::Password);
        tokenEdit->setPlaceholderText(DiscordBotSetup::hasBotToken(botDir()) ? tr("Token saved (paste to replace)")
                                                                             : tr("Bot token"));
        auto *saveToken = pillButton(tr("2. Save bot token"), control);
        tokenRow->addWidget(tokenEdit);
        tokenRow->addWidget(saveToken);
        tokenRow->addStretch(1);

        // Filled in from the token; editable in case a token's id differs.
        QHBoxLayout *inviteRow = row(layout);
        auto *appIdEdit = new QLineEdit(control);
        appIdEdit->setMinimumWidth(200);
        appIdEdit->setPlaceholderText(tr("Application ID (filled in from the token)"));
        appIdEdit->setText(QSettings().value(kApplicationIdKey).toString());
        auto *invite = pillButton(tr("3. Invite to a server"), control);
        inviteRow->addWidget(appIdEdit);
        inviteRow->addWidget(invite);
        inviteRow->addStretch(1);

        auto *status = mutedLabel(control);
        layout->addWidget(status);

        connect(portal, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(DiscordBotSetup::developerPortalUrl()));
        });
        connect(invite, &QPushButton::clicked, this, [appIdEdit, status] {
            const QString url = DiscordBotSetup::inviteUrl(appIdEdit->text());
            if (url.isEmpty()) {
                status->setText(tr("Paste the Application ID from the portal's General Information page."));
                return;
            }
            QSettings().setValue(kApplicationIdKey, appIdEdit->text().trimmed());
            QDesktopServices::openUrl(QUrl(url));
            status->setText(tr("Pick your server in the browser. The bot asks to connect, speak, and post now-playing messages."));
        });
        connect(saveToken, &QPushButton::clicked, this, [botDir, tokenEdit, appIdEdit, status] {
            const QString token = tokenEdit->text().trimmed();
            if (token.isEmpty())
                return;
            if (!DiscordBotSetup::isBotDir(botDir())) {
                status->setText(tr("Choose the bot folder first."));
                return;
            }
            // An older token still in bot/.env is cleared first, so the new
            // one stored next is the only copy.
            QString error;
            DiscordBotSetup::moveEnvTokenToStore(botDir(), &error);
            QString storeError;
            if (!DiscordBotSetup::storeBotToken(botDir(), token, &storeError)) {
                status->setText(tr("Could not save the token: %1").arg(storeError.toHtmlEscaped()));
                return;
            }
            tokenEdit->clear();
            tokenEdit->setPlaceholderText(tr("Token saved (paste to replace)"));
            const QString applicationId = DiscordBotSetup::applicationIdFromToken(token);
            if (!applicationId.isEmpty()) {
                appIdEdit->setText(applicationId);
                QSettings().setValue(kApplicationIdKey, applicationId);
            }
            QString message = applicationId.isEmpty()
                ? tr("Token saved, encrypted. Paste the Application ID from the portal's General Information page, then invite the bot.")
                : tr("Token saved, encrypted. Now invite the bot to your server.");
            if (!error.isEmpty())
                message += QStringLiteral("<br>") + tr("An old token is still in the bot folder: %1").arg(error.toHtmlEscaped());
            status->setText(message);
        });
        addRow(tr("Set up the bot"),
               tr("Create a bot in Discord, save its token, then invite it to your server"),
               control, QStringLiteral("discord bot developer portal invite token setup"));
    }

    // Pairing widgets are created before the run row so Start can auto-pair.
    QVBoxLayout *pairLayout = nullptr;
    QWidget *pairControl = column(columnWidget, &pairLayout);
    QHBoxLayout *pairRow = row(pairLayout);
    auto *codeEdit = new QLineEdit(pairControl);
    codeEdit->setMinimumWidth(130);
    codeEdit->setMaxLength(6);
    codeEdit->setPlaceholderText(tr("Pairing code"));
    auto *pairButton = pillButton(tr("Pair"), pairControl);
    auto *unpairButton = pillButton(tr("Unpair"), pairControl);
    pairRow->addWidget(codeEdit);
    pairRow->addWidget(pairButton);
    pairRow->addWidget(unpairButton);
    pairRow->addStretch(1);
    auto *pairStatus = mutedLabel(pairControl);
    pairLayout->addWidget(pairStatus);

    // Survives the status refreshes that every reachability check triggers,
    // so "Pairing..." and a pairing error stay until the next attempt.
    struct PairState {
        bool inProgress = false;
        QString error;
    };
    const auto pairState = std::make_shared<PairState>();
    const auto refresh = [bot, codeEdit, pairButton, unpairButton, pairStatus, pairState] {
        const bool paired = bot->isPaired();
        codeEdit->setVisible(!paired);
        pairButton->setVisible(!paired);
        unpairButton->setVisible(paired);
        if (!paired) {
            if (pairState->inProgress)
                pairStatus->setText(tr("Pairing..."));
            else if (!pairState->error.isEmpty())
                pairStatus->setText(tr("Pairing failed: %1").arg(pairState->error.toHtmlEscaped()));
            else
                pairStatus->setText(tr("Not paired. Start the bot here to pair automatically, or enter the code from its log (it lasts 5 minutes)."));
            return;
        }
        switch (bot->reachability()) {
        case DiscordBotClient::Reachability::Offline:
            pairStatus->setText(tr("Bot offline: nothing answered at %1.").arg(bot->address().toHtmlEscaped()));
            break;
        case DiscordBotClient::Reachability::Online:
            pairStatus->setText(tr("Paired and online. Right-click a song and choose Play in Discord."));
            break;
        default:
            pairStatus->setText(tr("Paired. Checking the bot..."));
            break;
        }
    };
    const auto autoPair = [bot, botDir, pairStatus, pairState] {
        if (bot->isPaired() || !isLoopbackAddress(bot->address()))
            return false;
        const QString code = DiscordBotSetup::readPairingCode(botDir());
        if (code.isEmpty())
            return false;
        pairState->inProgress = true;
        pairState->error.clear();
        pairStatus->setText(tr("Pairing with the bot on this PC..."));
        bot->pair(code);
        return true;
    };

    // Step 4: install and run, only on request.
    {
        QVBoxLayout *layout = nullptr;
        QWidget *control = column(columnWidget, &layout);
        QHBoxLayout *buttons = row(layout);
        auto *install = pillButton(tr("Install bot"), control);
        auto *start = pillButton(tr("Start bot"), control);
        auto *stop = pillButton(tr("Stop bot"), control);
        buttons->addWidget(install);
        buttons->addWidget(start);
        buttons->addWidget(stop);
        buttons->addStretch(1);
        auto *status = mutedLabel(control);
        layout->addWidget(status);
        const QList<QPushButton *> all{install, start, stop};
        const auto setBusy = [all](bool busy) {
            for (QPushButton *button : all)
                button->setEnabled(!busy);
        };

        connect(install, &QPushButton::clicked, this, [this, botDir, status, setBusy] {
            if (!DiscordBotSetup::isBotDir(botDir())) {
                status->setText(tr("Choose the bot folder first."));
                return;
            }
            const QString npm = QStandardPaths::findExecutable(QStringLiteral("npm"));
            if (QStandardPaths::findExecutable(QStringLiteral("node")).isEmpty() || npm.isEmpty()) {
                status->setText(tr("Node.js 22 or newer is needed. Get it from <a href=\"%1\">nodejs.org</a>, then press Install again.")
                                    .arg(DiscordBotSetup::nodeDownloadUrl()));
                return;
            }
            setBusy(true);
            status->setText(tr("Installing (npm ci)..."));
            runProcess(this, npm, {QStringLiteral("ci"), QStringLiteral("--omit=dev"), QStringLiteral("--no-audit"),
                                   QStringLiteral("--no-fund")},
                       botDir(), [status, setBusy](bool ok, const QString &output) {
                           setBusy(false);
                           status->setText(ok ? tr("Installed.") : tr("Install failed: %1").arg(lastLine(output)));
                       });
        });

        const auto runScript = [this, bot, botDir, status, setBusy, autoPair](const QString &command) {
            const QString script = DiscordBotSetup::startScriptPath(botDir());
            if (!QFileInfo::exists(script)) {
                status->setText(tr("scripts\\bot.ps1 was not found next to the bot folder."));
                return;
            }
            setBusy(true);
            status->setText(command == QLatin1String("stop") ? tr("Stopping...") : tr("Starting..."));
            runProcess(this, QStringLiteral("powershell.exe"),
                       {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                        QStringLiteral("-File"), script, command},
                       botDir(), [this, bot, command, status, setBusy, autoPair](bool ok, const QString &output) {
                           setBusy(false);
                           if (!ok) {
                               const QString reason = lastLine(output);
                               status->setText(command == QLatin1String("stop")
                                                   ? tr("The bot did not stop: %1").arg(reason)
                                                   : command == QLatin1String("restart")
                                                         ? tr("The bot did not restart: %1").arg(reason)
                                                         : tr("The bot did not start: %1").arg(reason));
                               bot->checkStatus();
                               return;
                           }
                           status->setText(command == QLatin1String("stop") ? tr("Bot stopped.")
                                                                             : tr("Bot running."));
                           bot->checkStatus();
                           if (command != QLatin1String("stop") && !autoPair())
                               QTimer::singleShot(1000, this, [autoPair] { autoPair(); });
                       },
                       // The bot reads DISCORD_BOT_TOKEN from here; it is not in bot/.env.
                       DiscordBotSetup::botProcessEnvironment(botDir()));
        };
        connect(start, &QPushButton::clicked, this, [runScript] { runScript(QStringLiteral("start")); });
        connect(stop, &QPushButton::clicked, this, [runScript] { runScript(QStringLiteral("stop")); });
        m_restartDiscordBot = [runScript] { runScript(QStringLiteral("restart")); };

        addRow(tr("Run the bot"),
               tr("It runs only after you start it here or with scripts\\bot.ps1, and stops when you stop it"),
               control, QStringLiteral("discord bot install start stop node"));
    }

    // Who the bot follows. Empty: the owner of the Discord application,
    // which the bot looks up itself.
    {
        auto *ownerEdit = new QLineEdit(columnWidget);
        ownerEdit->setMinimumWidth(200);
        ownerEdit->setPlaceholderText(tr("Your Discord user ID (optional)"));
        if (DiscordBotSetup::isBotDir(botDir()))
            ownerEdit->setText(DiscordBotSetup::envValue(
                [&] {
                    QFile env(DiscordBotSetup::envFilePath(botDir()));
                    return env.open(QIODevice::ReadOnly) ? QString::fromUtf8(env.readAll()) : QString();
                }(),
                QStringLiteral("OWNER_USER_ID")));
        connect(ownerEdit, &QLineEdit::editingFinished, this, [this, botDir, ownerEdit] {
            const QString id = ownerEdit->text().trimmed();
            if (!DiscordBotSetup::isBotDir(botDir()))
                return;
            if (!id.isEmpty() && !DiscordBotSetup::isValidGuildId(id)) { // same snowflake shape
                emit m_context.playerController.noticeShown(tr("A Discord user ID is a number of 17 to 20 digits."));
                return;
            }
            QString error;
            const bool ok = DiscordBotSetup::writeEnv(botDir(), {{QStringLiteral("OWNER_USER_ID"), id}}, &error);
            if (!ok)
                emit m_context.playerController.noticeShown(tr("Could not save: %1").arg(error));
        });
        addRow(tr("Who the bot follows"),
               tr("Leave empty to follow the owner of your Discord application. Otherwise paste your user ID "
                  "(Discord: Settings, Advanced, Developer Mode, then right-click your name, Copy User ID)."),
               ownerEdit, QStringLiteral("discord bot owner user id follow me voice channel"));
    }

    // Address and pairing.
    {
        auto *addressEdit = new QLineEdit(columnWidget);
        addressEdit->setMinimumWidth(270);
        addressEdit->setPlaceholderText(QString::fromLatin1(DiscordBotClient::kDefaultAddress));
        addressEdit->setText(bot->address());
        connect(addressEdit, &QLineEdit::editingFinished, this, [bot, addressEdit] {
            if (!bot->setAddress(addressEdit->text()))
                addressEdit->setText(bot->address());
            bot->checkStatus();
        });
        addRow(tr("Bot address"), tr("Leave as is when the bot runs on this PC"),
               addressEdit, QStringLiteral("discord bot voice channel address server"));
    }

    refresh();
    connect(bot, &DiscordBotClient::reachabilityChanged, pairControl, [refresh] { refresh(); });
    connect(pairButton, &QPushButton::clicked, this, [bot, codeEdit, pairButton, pairStatus, pairState] {
        const QString code = codeEdit->text().trimmed();
        if (code.isEmpty())
            return;
        pairState->inProgress = true;
        pairState->error.clear();
        pairButton->setEnabled(false);
        pairStatus->setText(tr("Pairing..."));
        bot->pair(code);
    });
    connect(codeEdit, &QLineEdit::returnPressed, pairButton, &QPushButton::click);
    connect(bot, &DiscordBotClient::pairingFinished, pairControl,
            [refresh, bot, codeEdit, pairButton, pairState](bool ok, const QString &message) {
                pairButton->setEnabled(true);
                codeEdit->clear();
                pairState->inProgress = false;
                pairState->error = ok ? QString() : message;
                refresh();
                if (ok)
                    bot->checkStatus();
            });
    connect(unpairButton, &QPushButton::clicked, this, [bot, refresh] {
        bot->unpair();
        refresh();
    });
    addRow(tr("Pair with the bot"),
           tr("Only a pairing token is kept here, protected like your other keys. The Discord bot token stays in the bot folder."),
           pairControl, QStringLiteral("discord bot pair pairing code token voice"));

    // Step 5: which servers the bot may play in (ALLOWED_GUILD_IDS).
    {
        QVBoxLayout *layout = nullptr;
        QWidget *control = column(columnWidget, &layout);
        QHBoxLayout *buttons = row(layout);
        auto *load = pillButton(tr("Load servers"), control);
        auto *save = pillButton(tr("Save and restart bot"), control);
        save->setEnabled(false);
        buttons->addWidget(load);
        buttons->addWidget(save);
        buttons->addStretch(1);
        auto *list = new QWidget(control);
        auto *listLayout = new QVBoxLayout(list);
        listLayout->setContentsMargins(0, 0, 0, 0);
        listLayout->setSpacing(4);
        layout->addWidget(list);
        auto *status = mutedLabel(control);
        layout->addWidget(status);

        connect(load, &QPushButton::clicked, this, [bot, status] {
            if (!bot->isPaired()) {
                status->setText(tr("Pair with the bot first."));
                return;
            }
            status->setText(tr("Loading..."));
            bot->fetchGuilds();
        });
        connect(bot, &DiscordBotClient::guildsFailed, control,
                [status](const QString &message) { status->setText(message.toHtmlEscaped()); });
        connect(bot, &DiscordBotClient::guildsReady, control,
                [list, listLayout, save, status](const QVector<DiscordBotClient::Guild> &guilds) {
                    qDeleteAll(list->findChildren<QCheckBox *>(Qt::FindDirectChildrenOnly));
                    for (const DiscordBotClient::Guild &guild : guilds) {
                        auto *box = new QCheckBox(mnemonicSafe(guild.name), list);
                        box->setProperty("guildId", guild.id);
                        box->setChecked(guild.allowed);
                        listLayout->addWidget(box);
                    }
                    save->setEnabled(!guilds.isEmpty());
                    status->setText(guilds.isEmpty() ? tr("The bot is in no server yet. Use the invite button above.")
                                                     : tr("Tick the servers the bot may play in."));
                });
        connect(save, &QPushButton::clicked, this, [this, botDir, list, status] {
            QStringList ids;
            for (QCheckBox *box : list->findChildren<QCheckBox *>(Qt::FindDirectChildrenOnly)) {
                const QString id = box->property("guildId").toString();
                if (box->isChecked() && DiscordBotSetup::isValidGuildId(id))
                    ids.append(id);
            }
            QString error;
            if (!DiscordBotSetup::writeEnv(botDir(), {{QStringLiteral("ALLOWED_GUILD_IDS"), ids.join(QLatin1Char(','))}},
                                           &error)) {
                status->setText(tr("Could not save: %1").arg(error.toHtmlEscaped()));
                return;
            }
            status->setText(tr("Saved %n server(s). Restarting the bot...", nullptr, ids.size()));
            if (m_restartDiscordBot)
                m_restartDiscordBot();
        });
        addRow(tr("Servers"), tr("Optional: tick servers to limit the bot to them. With none ticked it plays in every server you invited it to"),
               control, QStringLiteral("discord bot servers guilds allowlist"));
    }

    // Now-playing messages: one text channel per server, used by whichever
    // server the bot finds you in. Saved here and sent with every play.
    {
        QVBoxLayout *layout = nullptr;
        QWidget *control = column(columnWidget, &layout);
        QHBoxLayout *buttons = row(layout);
        auto *load = pillButton(tr("Load channels"), control);
        auto *colorButton = pillButton(tr("Message color"), control);
        const auto showColor = [colorButton] {
            const QColor color = DiscordBotClient::announceColor();
            QPixmap swatch(14, 14);
            swatch.fill(color);
            colorButton->setIcon(QIcon(swatch));
            colorButton->setToolTip(color.name());
        };
        showColor();
        connect(colorButton, &QPushButton::clicked, this, [this, showColor] {
            const QColor color = QColorDialog::getColor(DiscordBotClient::announceColor(), this,
                                                        tr("Now playing message color"));
            if (!color.isValid())
                return;
            DiscordBotClient::setAnnounceColor(color);
            showColor();
        });
        buttons->addWidget(load);
        buttons->addWidget(colorButton);
        buttons->addStretch(1);
        auto *list = new QWidget(control);
        auto *listLayout = new QVBoxLayout(list);
        listLayout->setContentsMargins(0, 0, 0, 0);
        listLayout->setSpacing(4);
        layout->addWidget(list);
        auto *status = mutedLabel(control);
        layout->addWidget(status);

        connect(load, &QPushButton::clicked, this, [bot, status] {
            if (!bot->isPaired()) {
                status->setText(tr("Pair with the bot first."));
                return;
            }
            status->setText(tr("Loading..."));
            bot->fetchGuilds();
        });
        connect(bot, &DiscordBotClient::guildsFailed, control,
                [status](const QString &message) { status->setText(message.toHtmlEscaped()); });
        connect(bot, &DiscordBotClient::guildsReady, control,
                [list, listLayout, status](const QVector<DiscordBotClient::Guild> &guilds) {
                    qDeleteAll(list->findChildren<QWidget *>(Qt::FindDirectChildrenOnly));
                    int shown = 0;
                    for (const DiscordBotClient::Guild &guild : guilds) {
                        if (!guild.allowed)
                            continue;
                        auto *line = new QWidget(list);
                        auto *lineLayout = new QHBoxLayout(line);
                        lineLayout->setContentsMargins(0, 0, 0, 0);
                        lineLayout->setSpacing(8);
                        auto *name = new QLabel(guild.name, line);
                        name->setTextFormat(Qt::PlainText);
                        name->setMinimumWidth(140);
                        auto *channels = new QComboBox(line);
                        channels->setMinimumWidth(180);
                        channels->addItem(tr("Off"), QString());
                        for (const DiscordBotClient::VoiceChannel &channel : guild.textChannels)
                            channels->addItem(QStringLiteral("#") + channel.name, channel.id);
                        const int saved = channels->findData(DiscordBotClient::announceChannel(guild.id));
                        channels->setCurrentIndex(qMax(0, saved));
                        const QString guildId = guild.id;
                        QObject::connect(channels, &QComboBox::currentIndexChanged, channels, [channels, guildId] {
                            DiscordBotClient::setAnnounceChannel(guildId, channels->currentData().toString());
                        });
                        lineLayout->addWidget(name);
                        lineLayout->addWidget(channels);
                        lineLayout->addStretch(1);
                        listLayout->addWidget(line);
                        ++shown;
                    }
                    status->setText(shown == 0
                                        ? tr("The bot is in no server it may play in yet.")
                                        : tr("Pick a channel per server. The bot needs View Channel, Send Messages and Embed Links there."));
                });
        addRow(tr("Now playing messages"),
               tr("When the bot starts a song, it posts \"Started playing\" in the channel you pick for the server you are in"),
               control, QStringLiteral("discord bot now playing message text channel announce"));
    }

    // Every row above, also ones added later, needs developer mode.
    for (Row &settingsRow : m_rows) {
        if (settingsRow.section == int(m_sections.size()) - 1)
            settingsRow.developerOnly = true;
    }
}
