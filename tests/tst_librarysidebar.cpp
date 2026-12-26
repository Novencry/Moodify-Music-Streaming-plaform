#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "FullscreenPlayer.h"
#include "HomePage.h"
#include "LibraryOrder.h"
#include "LibrarySidebar.h"
#include "LibrarySidebar_p.h"
#include "LocalLibrary.h"
#include "LyricsClient.h"
#include "LyricsPage.h"
#include "LyricsPage_p.h"
#include "MainWindow.h"
#include "Navigation.h"
#include "ArtistAboutCard.h"
#include "CountryChartsManager.h"
#include "NowPlayingPanel.h"
#include "NowPlayingSource.h"
#include "PlayerBar.h"
#include "PlayerController.h"
#include "SettingsPage.h"
#include "PlaylistPage.h"
#include "QuickPickCard.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "Theme.h"
#include "ToggleSwitch.h"
#include "TrackRegistry.h"
#include "UserProfile.h"

#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QLabel>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QPointer>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QSplitterHandle>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

#include <algorithm>
#include <memory>

using namespace moodify;

class TestLibrarySidebar : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<LocalLibrary> m_library;
    std::unique_ptr<UserProfile> m_profile;
    std::unique_ptr<AppContext> m_context;

    static void drag(QSplitterHandle *handle, int dx)
    {
        const QPoint from = handle->rect().center();
        QTest::mousePress(handle, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 10; ++i) {
            const QPoint to = handle->mapFromGlobal(handle->mapToGlobal(from)) + QPoint(dx / 10, 0);
            QTest::mouseMove(handle, to);
            QCoreApplication::processEvents();
        }
        QTest::mouseRelease(handle, Qt::LeftButton, {}, from);
        QCoreApplication::processEvents();
    }

    // Every shown panel lies inside the splitter and none overlap.
    static QString layoutProblem(const QSplitter *splitter)
    {
        int right = 0;
        for (int i = 0; i < splitter->count(); ++i) {
            const QWidget *panel = splitter->widget(i);
            if (!panel->isVisible())
                continue;
            if (panel->x() < right || panel->geometry().right() >= splitter->width())
                return QStringLiteral("panel %1 spans %2..%3 in a %4 px splitter")
                    .arg(i).arg(panel->x()).arg(panel->geometry().right()).arg(splitter->width());
            right = panel->geometry().right() + 1;
        }
        return {};
    }

    static QListWidget *list(LibrarySidebar &sidebar) { return sidebar.findChild<QListWidget *>(); }

    static QStringList titles(LibrarySidebar &sidebar)
    {
        QStringList result;
        for (int row = 0; row < list(sidebar)->count(); ++row)
            result.append(list(sidebar)->item(row)->data(detail::TitleRole).toString());
        return result;
    }

    // What a drop does to the list's model.
    static void dropBefore(LibrarySidebar &sidebar, const QString &title, const QString &beforeTitle)
    {
        const QStringList now = titles(sidebar);
        QVERIFY(now.contains(title) && now.contains(beforeTitle));
        QVERIFY(list(sidebar)->model()->moveRow({}, int(now.indexOf(title)), {},
                                                int(now.indexOf(beforeTitle))));
        QCoreApplication::processEvents();
        QTest::qWait(10);
    }

    // Right-clicks the entry and picks the pin action.
    static void togglePin(LibrarySidebar &sidebar, const QString &title)
    {
        QListWidget *view = list(sidebar);
        QListWidgetItem *item = view->item(int(titles(sidebar).indexOf(title)));
        QVERIFY(item);
        view->scrollToItem(item);
        const QPoint at = view->viewport()->mapTo(&sidebar, view->visualItemRect(item).center());
        bool picked = false;
        QTimer::singleShot(0, &sidebar, [&picked] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu)
                return;
            for (QAction *action : menu->actions()) {
                if (action->text() == QLatin1String("Pin to top") || action->text() == QLatin1String("Unpin")) {
                    action->trigger();
                    picked = true;
                }
            }
            menu->close();
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, at, sidebar.mapToGlobal(at));
        QCoreApplication::sendEvent(&sidebar, &event);
        QVERIFY(picked);
    }

private:
    // Settings would otherwise pick up the bot folder beside this build.
    void useStandInBotFolder()
    {
        const QString bot = m_dir.path() + QStringLiteral("/bot");
        QVERIFY(QDir().mkpath(bot + QStringLiteral("/src")));
        for (const QString &name : {QStringLiteral("/src/index.js"), QStringLiteral("/package.json")}) {
            QFile file(bot + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        QSettings().setValue(QStringLiteral("moodify/discordBot/folder"), bot);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifySidebarTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_librarysidebar"));
        QStandardPaths::setTestModeEnabled(true);
        QSettings settings;
        settings.clear();
        settings.setValue(QStringLiteral("moodify/ai/enabled"), false);
        settings.sync();
        m_library = std::make_unique<LocalLibrary>(m_dir.path() + QStringLiteral("/moodify.db"));
        m_profile = std::make_unique<UserProfile>(m_dir.path() + QStringLiteral("/profile.json"));
        m_context.reset(new AppContext{
            *Backend::instance(), *PlayerController::instance(), *Navigation::instance(),
            *ArtworkCache::instance(), *TrackRegistry::instance(), SampleData::instance(),
            *SavedLibrary::instance(), *m_library, *m_profile});
    }

    void init()
    {
        QSettings settings;
        settings.remove(QStringLiteral("moodify/library"));
        settings.remove(QStringLiteral("moodify/home"));
        for (const LocalPlaylist &playlist : m_library->playlists())
            m_library->deletePlaylist(playlist.id);
        for (const LocalFolder &folder : m_library->folders())
            m_library->deleteFolder(folder.id);
    }

    void panelsStayInsideAThinWindow()
    {
        MainWindow window(*m_context);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *splitter = window.findChild<QSplitter *>();
        auto *sidebar = window.findChild<LibrarySidebar *>();
        auto *panel = window.findChild<NowPlayingPanel *>();
        const auto check = [&](const char *step) {
            const QString problem = layoutProblem(splitter);
            QVERIFY2(problem.isEmpty(),
                     qPrintable(QStringLiteral("%1 px, %2: %3").arg(window.width()).arg(step, problem)));
        };
        for (const int width : {1440, 1090, 1080, 1000, 700, 680, 640}) {
            window.resize(width, 800);
            QTest::qWait(30);
            check("resized");
            sidebar->setCollapsed(false);
            QCoreApplication::processEvents();
            check("library open");
            for (const int dx : {200, -300, 120}) {
                drag(splitter->handle(1), dx);
                check("library dragged");
            }
            panel->show();
            QCoreApplication::processEvents();
            for (const int dx : {-200, 300, -80}) {
                drag(splitter->handle(2), dx);
                check("now playing dragged");
            }
            if (width < kWideLayoutWidth)
                panel->hide();
        }
    }

    void playlistsKeepTheirDraggedOrder()
    {
        for (const char *name : {"Alpha", "Bravo", "Charlie"})
            m_library->createPlaylist(QString::fromLatin1(name));
        {
            LibrarySidebar sidebar(*m_context);
            sidebar.resize(300, 800);
            sidebar.show();
            dropBefore(sidebar, QStringLiteral("Charlie"), QStringLiteral("Alpha"));
            QCOMPARE(titles(sidebar).mid(1),
                     (QStringList{QStringLiteral("Charlie"), QStringLiteral("Alpha"), QStringLiteral("Bravo")}));
            // Moving while a search hides the rest leaves the rest alone.
            auto *search = sidebar.findChild<QLineEdit *>(QStringLiteral("SidebarSearch"));
            search->setText(QStringLiteral("l")); // Charlie, Alpha, not Bravo
            dropBefore(sidebar, QStringLiteral("Alpha"), QStringLiteral("Charlie"));
            search->clear();
        }
        m_library->createPlaylist(QStringLiteral("Delta"));
        LibrarySidebar reopened(*m_context);
        QCOMPARE(titles(reopened).mid(1),
                 (QStringList{QStringLiteral("Alpha"), QStringLiteral("Charlie"), QStringLiteral("Bravo"),
                              QStringLiteral("Delta")}));
    }

    void pinnedPlaylistsStayOnTop()
    {
        const int folder = m_library->createFolder(QStringLiteral("Folder"));
        m_library->createPlaylist(QStringLiteral("Loose"));
        const int filed = m_library->createPlaylist(QStringLiteral("Filed"));
        QVERIFY(m_library->setPlaylistFolder(filed, folder));
        {
            LibrarySidebar sidebar(*m_context);
            sidebar.resize(300, 800);
            sidebar.show();
            QVERIFY(QTest::qWaitForWindowExposed(&sidebar));
            QVERIFY(!titles(sidebar).contains(QStringLiteral("Filed"))); // folder closed
            // Dropping the last entry first does not put it above the pins.
            dropBefore(sidebar, QStringLiteral("Loose"), titles(sidebar).first());
            QCOMPARE(titles(sidebar).indexOf(QStringLiteral("Loose")), 1);
            togglePin(sidebar, QStringLiteral("Loose"));
            QCOMPARE(titles(sidebar).indexOf(QStringLiteral("Loose")), 0);
            togglePin(sidebar, QStringLiteral("Liked Songs"));
            QVERIFY(titles(sidebar).indexOf(QStringLiteral("Liked Songs")) >= 1);
        }
        LibrarySidebar reopened(*m_context);
        QCOMPARE(titles(reopened).first(), QStringLiteral("Loose"));
        QVERIFY(titles(reopened).indexOf(QStringLiteral("Liked Songs")) >= 1);
    }

    void podcastsAndDownloadsStayOutOfTheWay()
    {
        m_library->createPlaylist(QStringLiteral("Alpha"));
        const QString podcasts = QStringLiteral("Podcasts"), downloaded = QStringLiteral("Downloaded");
        LibrarySidebar sidebar(*m_context);
        QVERIFY(!titles(sidebar).contains(podcasts));
        QVERIFY(!titles(sidebar).contains(downloaded));

        // The filter still leads to Podcasts, to subscribe to the first one.
        QPushButton *chip = nullptr;
        for (QPushButton *button : sidebar.findChildren<QPushButton *>()) {
            if (button->text() == podcasts)
                chip = button;
        }
        QVERIFY(chip);
        chip->click();
        QCOMPARE(titles(sidebar), QStringList{podcasts});
        chip->click();

        // With content they show up, last and not pinned.
        const QString feed = QStringLiteral("https://example.com/feed.xml");
        QVERIFY(m_library->addPodcastSubscription(feed, QStringLiteral("Show"), {}));
        QCOMPARE(titles(sidebar).last(), podcasts);
        QVERIFY(m_library->removePodcastSubscription(feed));
        QVERIFY(!titles(sidebar).contains(podcasts));
    }

    void homeTilesShowWhereTheUserHasBeen()
    {
        const int alpha = m_library->createPlaylist(QStringLiteral("Alpha"));
        m_library->createPlaylist(QStringLiteral("Bravo"));
        const auto tiles = [](const MainWindow &window) {
            QStringList names;
            for (const QuickPickCard *card : window.findChildren<QuickPickCard *>()) {
                if (!card->isHidden())
                    names.append(card->accessibleName());
            }
            return names;
        };
        {
            MainWindow window(*m_context);
            emit m_context->navigation.openLocalPlaylistRequested(alpha);
            emit m_context->navigation.openArtistRequested(QStringLiteral("Some Artist"));
            QCOMPARE(tiles(window).mid(0, 3), (QStringList{QStringLiteral("Some Artist"), QStringLiteral("Alpha"),
                                                           QStringLiteral("Bravo")}));
        }
        MainWindow reopened(*m_context);
        QCOMPARE(tiles(reopened).mid(0, 2), (QStringList{QStringLiteral("Some Artist"), QStringLiteral("Alpha")}));
        QVERIFY(m_library->deletePlaylist(alpha));
        QVERIFY(!tiles(reopened).contains(QStringLiteral("Alpha")));
    }

    void homeDoesNotScrollWhenTilesChange()
    {
        const int alpha = m_library->createPlaylist(QStringLiteral("Alpha"));
        QVector<Track> discover;
        for (int i = 0; i < 12; ++i) {
            Track track;
            track.id = QStringLiteral("d%1").arg(i);
            track.title = QStringLiteral("Song %1").arg(i);
            track.artist = QStringLiteral("Artist %1").arg(i);
            discover.append(track);
        }
        QVERIFY(m_library->saveSmartPlaylist(QStringLiteral("Discover Weekly"), QStringLiteral("discover-weekly"),
                                             {}, discover, QDateTime::currentSecsSinceEpoch()));
        MainWindow window(*m_context);
        window.resize(1000, 640);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.activateWindow();
        auto *home = window.findChild<HomePage *>();
        QScrollBar *bar = nullptr;
        for (QScrollArea *area : home->findChildren<QScrollArea *>()) {
            if (area->parentWidget() == home)
                bar = area->verticalScrollBar();
        }
        QVERIFY(bar);
        QTRY_VERIFY(bar->maximum() > 0);
        for (QuickPickCard *tile : home->findChildren<QuickPickCard *>()) {
            if (tile->isVisible() && tile->accessibleName() == QLatin1String("Alpha"))
                tile->setFocus();
        }
        QVERIFY(qobject_cast<QuickPickCard *>(QApplication::focusWidget()));
        bar->setValue(0);
        QVERIFY(m_library->renamePlaylist(alpha, QStringLiteral("Renamed")));
        QTest::qWait(400); // a smooth scroll would have run by now
        QCOMPARE(bar->value(), 0);
        QVERIFY(!qobject_cast<QuickPickCard *>(QApplication::focusWidget()));
    }

    void missingEntriesKeepTheirPlace()
    {
        LibraryOrder order;
        const QString a = QStringLiteral("a"), b = QStringLiteral("b"), c = QStringLiteral("c"),
                      remote = QStringLiteral("spotify:x");
        order.move({a, remote, b, c}, c, a); // a c remote b
        order.move({a, c, b}, b, QString()); // Spotify is disconnected now
        QVERIFY(order.rank(b) < order.rank(a));
        QVERIFY(order.rank(a) < order.rank(c));
        QCOMPARE(order.rank(remote), order.rank(c) + 1);
        QCOMPARE(LibraryOrder().rank(remote), order.rank(remote));
    }

    void djButtonPlaysTheirMusic()
    {
        MainWindow window(*m_context);
        window.resize(1300, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVector<Track> suggested;
        for (int i = 0; i < 30; ++i) {
            Track track;
            track.source = TrackSource::YouTube;
            track.id = QStringLiteral("mix%1").arg(i);
            track.title = QStringLiteral("Suggested %1").arg(i);
            track.artist = QStringLiteral("Artist %1").arg(i);
            track.durationSec = 200;
            suggested.append(track);
        }
        QVERIFY(m_library->saveSmartPlaylist(QStringLiteral("Discover Weekly"), QStringLiteral("discover-weekly"),
                                             {}, suggested, QDateTime::currentSecsSinceEpoch()));

        // Taken by the interceptor, as a Discord play would: no audio here.
        QVector<Track> played;
        PlayerController &controller = m_context->playerController;
        controller.setPlayInterceptor([&played](const Track &track, const QVector<Track> &context, int index) {
            played = context.at(index) == track ? context : QVector<Track>{};
            return true;
        });
        auto *sidebar = window.findChild<LibrarySidebar *>();
        for (const QString &title : titles(*sidebar))
            QVERIFY2(!title.contains(QLatin1String("DJ")), "the DJ is not a library entry");
        auto *button = sidebar->findChild<QPushButton *>(QStringLiteral("SidebarDj"));
        QVERIFY(button && button->isVisible());
        const auto click = [button] { QTest::mouseClick(button, Qt::LeftButton); };
        click();
        const QVector<Track> first = played;
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        click();
        controller.setPlayInterceptor({});

        const auto suggestedIn = [&suggested](const QVector<Track> &mix) {
            return std::count_if(mix.begin(), mix.end(),
                                 [&](const Track &track) { return suggested.contains(track); });
        };
        QVERIFY(suggestedIn(first) >= 20);
        QVERIFY(suggestedIn(played) >= 20);
        for (const Track &track : m_context->sampleData.tracks())
            QVERIFY2(!first.contains(track), qPrintable(track.title));
        QVERIFY2(first != played, "a second click is a new order");
        const QList<PlaylistPage *> pages = window.findChildren<PlaylistPage *>();
        QVERIFY2(pages.isEmpty(), "it plays without opening a playlist");
    }

    // Switched in the open window: flat while on, the backdrop back when off.
    // The panel shows the song, its artist and credits; the queue is one
    // click away and leads back.
    void nowPlayingPanelShowsTheSong()
    {
        NowPlayingPanel panel(*m_context);
        panel.resize(340, 900);
        panel.show();
        Track track;
        track.title = QStringLiteral("Raindance (feat. Tems)");
        track.artist = QStringLiteral("Dave");
        QVERIFY(QMetaObject::invokeMethod(&panel, "updateTrack", Q_ARG(Track, track)));
        const auto labels = [&panel] {
            QStringList shown;
            for (const QLabel *label : panel.findChildren<QLabel *>()) {
                if (label->isVisibleTo(&panel))
                    shown.append(label->text());
            }
            return shown;
        };
        QVERIFY(labels().contains(QStringLiteral("Tems")));
        QVERIFY(labels().contains(QStringLiteral("Featured artist")));
        ArtistAbout about;
        about.fans = 29580918;
        panel.findChild<ArtistAboutCard *>()->showAbout(about);
        QVERIFY(labels().contains(QStringLiteral("29,580,918 fans")));

        FollowButton *follow = panel.findChild<CreditsCard *>()->findChildren<FollowButton *>().last();
        follow->click();
        QVERIFY(m_context->savedLibrary.isArtistSaved(QStringLiteral("Tems")));
        QCOMPARE(follow->text(), QStringLiteral("Following"));
        follow->click();
        QVERIFY(!m_context->savedLibrary.isArtistSaved(QStringLiteral("Tems")));

        QVERIFY(!panel.isQueueViewShown());
        for (QPushButton *button : panel.findChildren<QPushButton *>()) {
            QVERIFY(button->text() != QLatin1String("Queue"));
            if (button->text() == QLatin1String("Open queue"))
                button->click();
        }
        QVERIFY(panel.isQueueViewShown());
        for (QToolButton *button : panel.findChildren<QToolButton *>()) {
            if (button->toolTip() == QLatin1String("Back to Now playing"))
                button->click();
        }
        QVERIFY(!panel.isQueueViewShown());
    }

    // Straight lines of the player bar icons fill whole pixels; a line
    // between two pixels shows as a gray blur.
    void playerBarIconsAreSharp()
    {
        const auto partial = [](const QString &name, bool row, int at) {
            const QImage image = Theme::iconPixmap(name, Qt::white, 20).toImage();
            int count = 0;
            for (int i = 0; i < 20; ++i) {
                const int alpha = (row ? image.pixelColor(i, at) : image.pixelColor(at, i)).alpha();
                count += alpha > 8 && alpha < 247;
            }
            return count;
        };
        QCOMPARE(partial(QStringLiteral("pip"), true, 7), 0);
        QCOMPARE(partial(QStringLiteral("pip"), false, 8), 0);
        QCOMPARE(partial(QStringLiteral("next"), false, 15), 0);
        QCOMPARE(partial(QStringLiteral("queue"), false, 5), 0);
        QCOMPARE(partial(QStringLiteral("fullscreen"), false, 6), 0);

        PlayerBar bar(*m_context);
        for (const QToolButton *button : bar.findChildren<QToolButton *>()) {
            if (button->property("moodifyIcon").isValid()) {
                QCOMPARE(button->iconSize(), QSize(20, 20));
                QCOMPARE(button->icon().availableSizes().value(0), QSize(20, 20));
            }
        }
    }

    void lyricsStayVisibleInLongSongs()
    {
        constexpr int kLines = 120;
        QString lrc;
        for (int i = 0; i < kLines; ++i)
            lrc += QStringLiteral("[%1:%2.00]Same words\n")
                       .arg(i * 2 / 60, 2, 10, QLatin1Char('0'))
                       .arg(i * 2 % 60, 2, 10, QLatin1Char('0'));
        LyricsPage page(*m_context);
        page.resize(900, 700);
        page.show();
        // No song is loaded, so the page waits for lyrics without a name.
        emit m_context->backend.lyrics()->lyricsReady(QString(), QString(), lrc,
                                                      LyricsClient::Format::Lrc,
                                                      QStringLiteral("test"));
        QTest::qWait(1200); // the lines have finished fading in

        QVector<LyricLine *> lines;
        for (QWidget *widget : page.findChildren<QWidget *>()) {
            if (auto *line = dynamic_cast<LyricLine *>(widget))
                lines.append(line);
        }
        QCOMPARE(lines.size(), kLines);
        const auto drawn = [&lines](int index) {
            QImage image(lines.at(index)->size(), QImage::Format_RGB32);
            image.fill(Qt::black);
            lines.at(index)->render(&image, {}, {}, QWidget::DrawChildren);
            int brightest = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x)
                    brightest = qMax(brightest, qGray(image.pixel(x, y)));
            }
            return brightest;
        };
        // Lines equally far from the sung one look the same, early or late.
        QVERIFY(drawn(10) > 0);
        for (const int index : {34, 60, 90, kLines - 1})
            QCOMPARE(drawn(index), drawn(10));

        // The line being sung is at full strength near the end of the song.
        emit m_context->playerController.positionMillisecondsChanged(201500, 240000);
        QTest::qWait(700); // its highlight has settled
        QCOMPARE(drawn(100), 255);
    }

    // A lyric line repainting on its own must match the page around it;
    // otherwise its box shows on the backdrop.
    void lyricLinesLeaveNoBoxes_data()
    {
        QTest::addColumn<bool>("fullscreen");
        QTest::newRow("lyrics page") << false;
        QTest::newRow("fullscreen") << true;
    }

    void lyricLinesLeaveNoBoxes()
    {
        QFETCH(bool, fullscreen);
        QSettings().setValue(QStringLiteral("moodify/lyrica/enabled"), false);
        std::unique_ptr<QWidget> page;
        if (fullscreen)
            page = std::make_unique<FullscreenPlayer>(*m_context);
        else
            page = std::make_unique<LyricsPage>(*m_context);
        page->resize(900, 700);
        page->show();
        QVERIFY(QTest::qWaitForWindowExposed(page.get()));
        const auto onScreen = [&page] {
            QCoreApplication::processEvents();
            return page->screen()->grabWindow(page->winId()).toImage();
        };
        Track track; // no title, so no lyrics are looked up
        track.color1 = QColor(200, 60, 40);
        track.color2 = QColor(40, 90, 160);
        if (fullscreen)
            emit m_context->playerController.trackChanged(track);
        else
            static_cast<LyricsPage *>(page.get())->setTrack(track);
        emit m_context->backend.lyrics()->lyricsReady(QString(), QString(),
                                                      QStringLiteral("One\nTwo\nThree"),
                                                      LyricsClient::Format::Plain,
                                                      QStringLiteral("test"));
        QTest::qWait(1500); // backdrop and fades have settled, nothing plays
        page->update();
        QVERIFY(!onScreen().isNull());
        QTest::qWait(2500);
        QWidget *child = nullptr;
        for (QWidget *widget : page->findChildren<QWidget *>()) {
            if (auto *line = dynamic_cast<LyricLine *>(widget); line && line->isVisible())
                child = line;
        }
        QVERIFY(child);
        child->update();
        QTest::qWait(50);
        const QImage lineOnly = onScreen();
        page->update();
        const QImage whole = onScreen();
        QCOMPARE(lineOnly.size(), whole.size());
        int difference = 0;
        for (int y = 0; y < whole.height(); ++y) {
            for (int x = 0; x < whole.width(); ++x) {
                const QRgb a = lineOnly.pixel(x, y);
                const QRgb b = whole.pixel(x, y);
                difference = qMax(difference, qMax(qAbs(qRed(a) - qRed(b)),
                                                   qMax(qAbs(qGreen(a) - qGreen(b)),
                                                        qAbs(qBlue(a) - qBlue(b)))));
            }
        }
        QVERIFY2(difference <= 1, qPrintable(QString::number(difference))); // 1 is rounding
        QSettings().remove(QStringLiteral("moodify/lyrica/enabled"));
    }

    void coversStayWithinTheirBudget()
    {
        constexpr int kCovers = 80; // 80 MB at full size
        ArtworkCache &cache = *ArtworkCache::instance();
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                            + QStringLiteral("/artwork/");
        const auto key = [](int i) { return QStringLiteral("budget-%1").arg(i); };
        const auto url = [](int i) { return QStringLiteral("https://covers.invalid/%1.jpg").arg(i); };
        // On disk already, so nothing is downloaded.
        for (int i = 0; i < kCovers; ++i) {
            QImage image(512, 512, QImage::Format_RGB32);
            image.fill(QColor::fromHsv(i * 4, 200, 200));
            const QByteArray name = (key(i) + QLatin1Char('|') + url(i)).toUtf8();
            QVERIFY(image.save(dir + QString::fromLatin1(
                QCryptographicHash::hash(name, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".png")));
        }
        for (int i = 0; i < kCovers; ++i) {
            cache.requestArtwork(key(i), url(i));
            QTRY_VERIFY(!cache.artworkImageFor(key(i)).isNull());
        }
        QVERIFY(cache.fullSizeBytes() > 0);
        QVERIFY(cache.fullSizeBytes() <= 16 * 1024 * 1024);
        // None went back to a placeholder, and the newest is still whole.
        for (int i = 0; i < kCovers; ++i)
            QVERIFY(cache.artworkImageFor(key(i)).width() >= 160);
        QCOMPARE(cache.artworkImageFor(key(kCovers - 1)).width(), 512);
        // An old one shrank, and is whole again once shown large.
        QCOMPARE(cache.artworkImageFor(key(0)).width(), 160);
        QVERIFY(!cache.artworkFor(key(0), 512).isNull());
        QTRY_VERIFY_WITH_TIMEOUT((cache.artworkFor(key(0), 512),
                                  cache.artworkImageFor(key(0)).width() == 512), 6000);
        QVERIFY(cache.fullSizeBytes() <= 16 * 1024 * 1024);
    }

    // A playing song repaints the progress slider only when it moves.
    void progressRepaintsOnlyWhenItMoves()
    {
        struct Paints : QObject
        {
            int count = 0;
            bool eventFilter(QObject *, QEvent *event) override
            {
                count += event->type() == QEvent::Paint;
                return false;
            }
        } paints;
        QSlider slider(Qt::Horizontal);
        slider.resize(500, 20);
        slider.show();
        QVERIFY(QTest::qWaitForWindowExposed(&slider));
        const int duration = 250000; // half a second per pixel
        showProgress(&slider, 10000, duration);
        QTest::qWait(50);
        slider.installEventFilter(&paints);
        for (int ms = 10033; ms < 10400; ms += 33) {
            showProgress(&slider, ms, duration);
            QTest::qWait(5);
        }
        QCOMPARE(paints.count, 0);
        QCOMPARE(slider.value(), 10000);
        showProgress(&slider, 10600, duration);
        QTRY_COMPARE(paints.count, 1);
        showProgress(&slider, 9000, duration); // seeking back
        QCOMPARE(slider.value(), 9000);
        showProgress(&slider, duration - 1, duration);
        showProgress(&slider, duration, duration);
        QCOMPARE(slider.value(), duration);
    }

    void creditsNameEveryArtist()
    {
        const auto names = [](const char *artist, const char *title) {
            Track track;
            track.artist = QString::fromUtf8(artist);
            track.title = QString::fromUtf8(title);
            QStringList out;
            for (const ArtistCredit &credit : creditedArtists(track))
                out.append((credit.featured ? QStringLiteral("+") : QString()) + credit.name);
            return out.join(QLatin1Char('|'));
        };
        QCOMPARE(names("Dave, Tems", "Raindance (feat. Tems)"), QStringLiteral("Dave|Tems"));
        QCOMPARE(names("Drake ft. Future & Tems", "Wait"), QStringLiteral("Drake|+Future|+Tems"));
        QCOMPARE(names("A", "Song [feat. B, C and D]"), QStringLiteral("A|+B|+C|+D"));
        QCOMPARE(names("Tyler, The Creator", "EARFQUAKE"), QStringLiteral("Tyler, The Creator"));
        QCOMPARE(names("Simon & Garfunkel", "The Boxer"), QStringLiteral("Simon & Garfunkel"));
        QCOMPARE(names("Daft Punk", "Defeat the Feat"), QStringLiteral("Daft Punk"));
        QCOMPARE(names("", "Untitled"), QString());
    }

    // Changing the font size rebuilds the window, on Settings, in the new size.
    void fontSizeRebuildsTheWindow()
    {
        useStandInBotFolder();
        QPointer<MainWindow> window = new MainWindow(*m_context);
        window->show();
        emit m_context->navigation.openSettingsRequested();
        auto *page = window->findChild<SettingsPage *>();
        QVERIFY(page);
        const int row = window->findChild<QListWidget *>()->sizeHintForRow(0);
        Theme::setFontScale(1.5);
        emit page->fontScaleChanged();
        QTRY_VERIFY(!window);
        MainWindow *fresh = nullptr;
        for (QWidget *top : qApp->topLevelWidgets()) {
            if (auto *candidate = qobject_cast<MainWindow *>(top))
                fresh = candidate;
        }
        QVERIFY(fresh);
        auto *shown = fresh->findChild<SettingsPage *>();
        QVERIFY(shown && shown->isVisible());
        QCOMPARE(fresh->findChild<QListWidget *>()->sizeHintForRow(0), qRound(row * 1.5));
        Theme::setFontScale(1.0);
        delete fresh;
    }

    // Keys pressed while Settings records a shortcut do not run one.
    void recordingAShortcutRunsNothing()
    {
        MainWindow window(*m_context);
        window.show();
        QKeySequenceEdit edit(&window);
        edit.show();
        window.activateWindow();
        edit.setFocus();
        QTRY_VERIFY(edit.hasFocus());
        PlayerController &player = m_context->playerController;
        const bool muted = player.muted();
        QTest::keyClick(&edit, Qt::Key_M, Qt::ControlModifier);
        QCOMPARE(player.muted(), muted);
        QCOMPARE(edit.keySequence(), QKeySequence(Qt::CTRL | Qt::Key_M));
        edit.hide();
        window.setFocus();
        QTest::keyClick(&window, Qt::Key_M, Qt::ControlModifier);
        QCOMPARE(player.muted(), !muted);
        player.toggleMute();
    }

    // The profile, notification and create menus are one solid fill in Minimal.
    void minimalMenusAreFlat()
    {
        QSettings().setValue(QStringLiteral("moodify/settings/developerMode"), true);
        MainWindow window(*m_context);
        window.resize(1200, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // The colors down the empty right margin of a button's menu.
        const auto marginColors = [&window](const QString &tooltip) {
            QSet<QRgb> colors;
            for (QToolButton *button : window.findChildren<QToolButton *>()) {
                if (button->toolTip() != tooltip || !button->isVisible())
                    continue;
                button->click();
                QWidget *menu = QApplication::activePopupWidget();
                if (!menu)
                    return colors;
                const QImage image = menu->grab().toImage();
                for (int y = 20; y < image.height() - 20; ++y)
                    colors.insert(image.pixel(image.width() - 3, y));
                menu->close();
                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                break;
            }
            return colors;
        };
        const QStringList menus{QStringLiteral("You"), QStringLiteral("Notifications"),
                                QStringLiteral("Create playlist or folder")};
        for (const QString &menu : menus)
            QVERIFY2(marginColors(menu).size() > 1, qPrintable(menu));

        const auto restore = qScopeGuard([] {
            Theme::setMinimal(false);
            QSettings().remove(QStringLiteral("moodify/settings/developerMode"));
        });
        Theme::setMinimal(true);
        QTest::qWait(400);
        for (const QString &menu : menus)
            QCOMPARE(marginColors(menu), QSet<QRgb>{Theme::menuSurface().rgb()});
    }

    void minimalThemeSwitchesLive()
    {
        QSettings settings;
        settings.setValue(QStringLiteral("moodify/settings/developerMode"), true);
        useStandInBotFolder();
        settings.sync();

        MainWindow window(*m_context);
        window.resize(1200, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        emit m_context->navigation.openSettingsRequested();
        ToggleSwitch *minimal = nullptr;
        for (ToggleSwitch *toggle : window.findChildren<ToggleSwitch *>()) {
            if (toggle->accessibleName() == QLatin1String("Minimal theme"))
                minimal = toggle;
        }
        QVERIFY(minimal);
        const auto edge = [&window] { return window.grab().toImage().pixelColor(3, 3); };
        QTRY_VERIFY(edge() != Theme::background());
        // Home sits left of the search with a gap in Minimal only.
        const auto homeGap = [&window] {
            const auto *search = window.findChild<QLineEdit *>(QStringLiteral("GlobalSearch"));
            for (const QToolButton *button : window.findChildren<QToolButton *>()) {
                if (button->property("homeButton").toBool())
                    return search->geometry().left() - button->geometry().right();
            }
            return -1;
        };
        QTRY_VERIFY(homeGap() > 40);
        minimal->click();
        QCOMPARE(edge(), Theme::background());
        QTRY_VERIFY(homeGap() >= 0 && homeGap() < 16);
        // Hover highlights on the title bar are round, not square.
        for (QToolButton *button : window.findChildren<QToolButton *>()) {
            if (button->toolTip() != QLatin1String("You"))
                continue;
            button->setAttribute(Qt::WA_UnderMouse);
            const QImage hovered = window.grab(QRect(button->mapTo(&window, QPoint()), button->size())).toImage();
            QCOMPARE(hovered.pixelColor(1, 1), Theme::background());
            QVERIFY(hovered.pixelColor(hovered.width() / 2, 3) != Theme::background());
            button->setAttribute(Qt::WA_UnderMouse, false);
        }
        // The open search and its list are one sheet: same line, same fill.
        auto *search = window.findChild<QLineEdit *>(QStringLiteral("GlobalSearch"));
        window.findChild<CountryChartsManager *>()->setSearchHistory(
            {QStringLiteral("esdee kid"), QStringLiteral("central cee"), QStringLiteral("lil tjay")});
        window.activateWindow();
        search->setFocus();
        auto *list = window.findChild<QListView *>(QStringLiteral("SearchCompleterPopup"));
        QTRY_VERIFY(list && list->isVisible());
        QTest::qWait(300);
        const QImage open = window.grab().toImage();
        const QWidget *popup = list->parentWidget();
        const QPoint popupAt = popup->mapTo(&window, QPoint());
        const QPoint barAt = search->mapTo(&window, QPoint());
        QCOMPARE(open.pixelColor(popupAt + QPoint(0, 40)), open.pixelColor(barAt + QPoint(100, 0)));
        QCOMPARE(open.pixelColor(popupAt + QPoint(3, 40)), open.pixelColor(barAt + QPoint(100, 4)));
        search->clearFocus();
        minimal->click();
        QVERIFY(!Theme::minimal());
        QTRY_VERIFY(homeGap() > 40);
        QTRY_VERIFY(edge() != Theme::background());
        settings.remove(QStringLiteral("moodify/settings/developerMode"));
    }
};

QTEST_MAIN(TestLibrarySidebar)
#include "tst_librarysidebar.moc"
