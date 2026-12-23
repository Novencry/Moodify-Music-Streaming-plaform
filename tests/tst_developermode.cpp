#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "DiscordBotClient.h"
#include "DiscordBotSetup.h"
#include "DiscordRemote.h"
#include "LocalLibrary.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "SettingsPage.h"
#include "ToggleSwitch.h"
#include "Theme.h"
#include "TrackMenu.h"
#include "TrackRegistry.h"
#include "UserProfile.h"

#include <QDir>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace moodify;

class TestDeveloperMode : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<LocalLibrary> m_library;
    std::unique_ptr<UserProfile> m_profile;
    std::unique_ptr<AppContext> m_context;

    // Titles of the shown Settings rows and sections that are about the bot.
    static QStringList botLabels(const SettingsPage &page)
    {
        QStringList shown;
        for (const QLabel *label : page.findChildren<QLabel *>()) {
            static const QStringList titles{
                QStringLiteral("Discord voice bot"), QStringLiteral("Bot folder"), QStringLiteral("Set up the bot"),
                QStringLiteral("Run the bot"), QStringLiteral("Bot address"), QStringLiteral("Pair with the bot"),
                QStringLiteral("Who the bot follows")};
            if (titles.contains(label->text()) && label->isVisibleTo(&page))
                shown.append(label->text());
        }
        return shown;
    }

    // Shown Settings rows and section headers from top to bottom.
    static QVector<const QWidget *> shownRows(const SettingsPage &page)
    {
        const QWidget *toggleRow = developerToggle(page)->parentWidget();
        const QLayout *column = toggleRow->parentWidget()->layout();
        QVector<const QWidget *> shown;
        for (int i = 0; i < column->count(); ++i) {
            if (const QWidget *widget = column->itemAt(i)->widget(); widget && widget->isVisibleTo(&page))
                shown.append(widget);
        }
        return shown;
    }

    static ToggleSwitch *developerToggle(const SettingsPage &page)
    {
        for (ToggleSwitch *toggle : page.findChildren<ToggleSwitch *>()) {
            if (toggle->accessibleName() == QLatin1String("Developer mode"))
                return toggle;
        }
        return nullptr;
    }

    QStringList discordActions() const
    {
        QWidget parent;
        Track track;
        track.title = QStringLiteral("Song");
        track.artist = QStringLiteral("Artist");
        QStringList texts;
        // The menu runs its own event loop until it is closed.
        QTimer::singleShot(0, &parent, [&texts] {
            if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (const QAction *action : menu->actions()) {
                    if (action->text().contains(QLatin1String("Discord")))
                        texts.append(action->text());
                }
                menu->close();
            }
        });
        TrackMenus::show(*m_context, &parent, track, {});
        QTest::qWait(20);
        return texts;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyDeveloperModeTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_developermode"));
        QStandardPaths::setTestModeEnabled(true);
        QSettings settings;
        settings.clear();
        settings.setValue(QStringLiteral("moodify/ai/enabled"), false);
        // A stand-in bot folder: Settings would otherwise pick up the real
        // one next to this build and move the token out of its .env.
        const QString bot = m_dir.path() + QStringLiteral("/bot");
        QVERIFY(QDir().mkpath(bot + QStringLiteral("/src")));
        for (const QString &name : {QStringLiteral("/src/index.js"), QStringLiteral("/package.json")}) {
            QFile file(bot + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        settings.setValue(QStringLiteral("moodify/discordBot/folder"), bot);
        settings.sync();
        QCOMPARE(DiscordBotSetup::configuredBotDir(), bot);
        QVERIFY(DiscordBotSetup::storeBotToken(bot, QStringLiteral("stand-in"), nullptr));

        m_library = std::make_unique<LocalLibrary>(m_dir.path() + QStringLiteral("/moodify.db"));
        m_profile = std::make_unique<UserProfile>(m_dir.path() + QStringLiteral("/profile.json"));
        m_context.reset(new AppContext{
            *Backend::instance(), *PlayerController::instance(), *Navigation::instance(),
            *ArtworkCache::instance(), *TrackRegistry::instance(), SampleData::instance(),
            *SavedLibrary::instance(), *m_library, *m_profile});
    }

    void botNeedsDeveloperMode()
    {
        SettingsPage page(*m_context);
        ToggleSwitch *developer = developerToggle(page);
        QVERIFY(developer);
        auto *search = page.findChild<QLineEdit *>(QStringLiteral("SettingsSearch"));
        QVERIFY(search);

        QVERIFY(!developer->isChecked()); // off on a new install
        QVERIFY(!DiscordRemote::isAvailable());
        QCOMPARE(discordActions(), QStringList());
        QCOMPARE(botLabels(page), QStringList());
        search->setText(QStringLiteral("discord"));
        QCOMPARE(botLabels(page), QStringList());
        search->clear();

        developer->click();
        QVERIFY(DiscordRemote::isAvailable());
        QCOMPARE(discordActions(), QStringList{QStringLiteral("Play in Discord")});
        QCOMPARE(botLabels(page).size(), 7);

        developer->click();
        QVERIFY(!DiscordRemote::isAvailable());
        QCOMPARE(discordActions(), QStringList());
        QCOMPARE(botLabels(page), QStringList());

        // The toggle is the last setting, and all it unlocks comes after it.
        const QVector<const QWidget *> normal = shownRows(page);
        QCOMPARE(normal.last(), developer->parentWidget());
        developer->click();
        const QVector<const QWidget *> all = shownRows(page);
        QVERIFY(all.size() > normal.size());
        QCOMPARE(all.first(normal.size()), normal);
        developer->click();
        QCOMPARE(shownRows(page), normal);

        // Not even a direct call starts the bot.
        DiscordRemote *remote = m_context->backend.discordRemote();
        Track track;
        track.title = QStringLiteral("Song");
        remote->play({track});
        QVERIFY(!remote->isStarting());
    }

    // Minimal is offered under Developer mode only, keeps the theme mode the
    // user had, and is off again without Developer mode.
    void minimalThemeNeedsDeveloperMode()
    {
        SettingsPage page(*m_context);
        ToggleSwitch *developer = developerToggle(page);
        ToggleSwitch *minimal = nullptr;
        for (ToggleSwitch *toggle : page.findChildren<ToggleSwitch *>()) {
            if (toggle->accessibleName() == QLatin1String("Minimal theme"))
                minimal = toggle;
        }
        QVERIFY(minimal);
        QVERIFY(!minimal->isVisibleTo(&page));
        Theme::setThemeMode(Theme::ThemeMode::Light);
        const QColor text = Theme::text();
        const QColor accent = Theme::accent();

        developer->click();
        QVERIFY(minimal->isVisibleTo(&page));
        QVERIFY(!Theme::minimal());
        minimal->click();
        QVERIFY(Theme::minimal());
        QVERIFY(Theme::darkMode());
        QVERIFY(Theme::accent() != accent);
        Track track;
        track.title = QStringLiteral("Song");
        const QColor calm = Theme::accent();
        Theme::applyTrackTheme(track);
        QCOMPARE(Theme::accent(), calm); // the same for every song

        developer->click();
        QVERIFY(!Theme::minimal());
        QVERIFY(!minimal->isChecked());
        QVERIFY(!Theme::darkMode());
        QCOMPARE(Theme::themeMode(), Theme::ThemeMode::Light);
        QCOMPARE(Theme::text(), text);

        // A saved choice alone does not turn it on at startup.
        QSettings().setValue(QStringLiteral("moodify/settings/minimalTheme"), true);
        Theme::loadMinimal();
        QVERIFY(!Theme::minimal());
        QSettings().remove(QStringLiteral("moodify/settings/minimalTheme"));
        Theme::setThemeMode(Theme::ThemeMode::Dynamic);
    }
};

QTEST_MAIN(TestDeveloperMode)
#include "tst_developermode.moc"
