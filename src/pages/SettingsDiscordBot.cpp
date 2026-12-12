#include "SettingsPage.h"

#include "AppContext.h"
#include "Backend.h"
#include "DiscordBotClient.h"
#include "DiscordBotSetup.h"
#include "MnemonicText.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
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
                const QString &workingDir, std::function<void(bool ok, const QString &output)> done)
{
    auto *process = new QProcess(owner);
    process->setWorkingDirectory(workingDir);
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
    m_context.backend.discordBot()->checkStatus();
}

void SettingsPage::addDiscordBotSection(QWidget *columnWidget)
{
    DiscordBotClient *bot = m_context.backend.discordBot();
    addSection(tr("Discord voice bot"));

    // Bot folder: where bot/ lives on this PC (found next to the build).
    auto *folderEdit = new QLineEdit(columnWidget);
    {
        QString folder = QSettings().value(kFolderKey).toString();
        if (!DiscordBotSetup::isBotDir(folder))
            folder = DiscordBotSetup::findBotDir(QCoreApplication::applicationDirPath());
        folderEdit->setText(folder);
    }
    folderEdit->setPlaceholderText(tr("Folder that contains the bot (bot\\src\\index.js)"));
    const auto botDir = [folderEdit] { return folderEdit->text().trimmed(); };
    {
        QVBoxLayout *layout = nullptr;
        QWidget *control = column(columnWidget, &layout);
        QHBoxLayout *line = row(layout);
        folderEdit->setParent(control);
        folderEdit->setFixedWidth(270);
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

        QHBoxLayout *inviteRow = row(layout);
        auto *appIdEdit = new QLineEdit(control);
        appIdEdit->setFixedWidth(200);
        appIdEdit->setPlaceholderText(tr("Application ID"));
        appIdEdit->setText(QSettings().value(kApplicationIdKey).toString());
        auto *invite = pillButton(tr("2. Invite to a server"), control);
        inviteRow->addWidget(appIdEdit);
        inviteRow->addWidget(invite);
        inviteRow->addStretch(1);

        QHBoxLayout *tokenRow = row(layout);
        auto *tokenEdit = new QLineEdit(control);
        tokenEdit->setFixedWidth(200);
        tokenEdit->setEchoMode(QLineEdit::Password);
        tokenEdit->setPlaceholderText(tr("Bot token"));
        auto *saveToken = pillButton(tr("3. Save token to bot folder"), control);
        tokenRow->addWidget(tokenEdit);
        tokenRow->addWidget(saveToken);
        tokenRow->addStretch(1);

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
            status->setText(tr("Pick your server in the browser. The bot only asks for Connect and Speak."));
        });
        connect(saveToken, &QPushButton::clicked, this, [botDir, tokenEdit, status] {
            const QString token = tokenEdit->text().trimmed();
            if (token.isEmpty())
                return;
            QString error;
            const bool ok = DiscordBotSetup::writeEnv(botDir(), {{QStringLiteral("DISCORD_BOT_TOKEN"), token}}, &error);
            tokenEdit->clear();
            status->setText(ok ? tr("Token saved to %1 only. Restart the bot if it is running.")
                                     .arg(DiscordBotSetup::envFilePath(botDir()).toHtmlEscaped())
                               : tr("Could not save the token: %1").arg(error.toHtmlEscaped()));
        });
        addRow(tr("Set up the bot"),
               tr("Create a bot in Discord, invite it, then hand its token to the bot folder"),
               control, QStringLiteral("discord bot developer portal invite token setup"));
    }

    // Pairing widgets are created before the run row so Start can auto-pair.
    QVBoxLayout *pairLayout = nullptr;
    QWidget *pairControl = column(columnWidget, &pairLayout);
    QHBoxLayout *pairRow = row(pairLayout);
    auto *codeEdit = new QLineEdit(pairControl);
    codeEdit->setFixedWidth(130);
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

    const auto refresh = [bot, codeEdit, pairButton, unpairButton, pairStatus] {
        const bool paired = bot->isPaired();
        codeEdit->setVisible(!paired);
        pairButton->setVisible(!paired);
        unpairButton->setVisible(paired);
        if (!paired) {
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
    const auto autoPair = [bot, botDir, pairStatus] {
        if (bot->isPaired() || !isLoopbackAddress(bot->address()))
            return false;
        const QString code = DiscordBotSetup::readPairingCode(botDir());
        if (code.isEmpty())
            return false;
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
                               status->setText(tr("The bot did not %1: %2").arg(command, lastLine(output)));
                               bot->checkStatus();
                               return;
                           }
                           status->setText(command == QLatin1String("stop") ? tr("Bot stopped.")
                                                                             : tr("Bot running."));
                           bot->checkStatus();
                           if (command != QLatin1String("stop") && !autoPair())
                               QTimer::singleShot(1000, this, [autoPair] { autoPair(); });
                       });
        };
        connect(start, &QPushButton::clicked, this, [runScript] { runScript(QStringLiteral("start")); });
        connect(stop, &QPushButton::clicked, this, [runScript] { runScript(QStringLiteral("stop")); });
        m_restartDiscordBot = [runScript] { runScript(QStringLiteral("restart")); };

        addRow(tr("Run the bot"),
               tr("It runs only after you start it here or with scripts\\bot.ps1, and stops when you stop it"),
               control, QStringLiteral("discord bot install start stop node"));
    }

    // Address and pairing.
    {
        auto *addressEdit = new QLineEdit(columnWidget);
        addressEdit->setFixedWidth(270);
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
    connect(pairButton, &QPushButton::clicked, this, [bot, codeEdit, pairButton, pairStatus] {
        const QString code = codeEdit->text().trimmed();
        if (code.isEmpty())
            return;
        pairButton->setEnabled(false);
        pairStatus->setText(tr("Pairing..."));
        bot->pair(code);
    });
    connect(codeEdit, &QLineEdit::returnPressed, pairButton, &QPushButton::click);
    connect(bot, &DiscordBotClient::pairingFinished, pairControl,
            [refresh, bot, codeEdit, pairButton, pairStatus](bool ok, const QString &message) {
                pairButton->setEnabled(true);
                codeEdit->clear();
                refresh();
                if (!ok)
                    pairStatus->setText(message.toHtmlEscaped());
                else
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
        addRow(tr("Servers"), tr("The bot refuses to play anywhere you have not ticked"),
               control, QStringLiteral("discord bot servers guilds allowlist"));
    }
}
