#include "MainWindow.h"

#include "LibrarySidebar.h"
#include "Navigation.h"
#include "NowPlayingPanel.h"
#include "PlayerBar.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "Theme.h"
#include "Track.h"

#include <QApplication>
#include <QDateTime>
#include <QIcon>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QListWidget>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QSettings>
#include <QTimer>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <functional>


using namespace moodify;
namespace {



void fileLogger(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    const char *level = "INFO";
    switch (type) {
    case QtDebugMsg:
        level = "DEBUG";
        break;
    case QtInfoMsg:
        level = "INFO";
        break;
    case QtWarningMsg:
        level = "WARN";
        break;
    case QtCriticalMsg:
        level = "CRIT";
        break;
    case QtFatalMsg:
        level = "FATAL";
        break;
    }

    const QString line = QStringLiteral("[%1] %2 %3\n")
                             .arg(QDateTime::currentDateTime().toString(
                                      QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                  QString::fromLatin1(level), message);

    static const QString logDir = [] {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(dir);
        return dir;
    }();

    QFile file(logDir + QStringLiteral("/MusicPlayer.log"));
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.write(line.toUtf8());
        file.close();
    }
}





void applyStartPage(MainWindow &window)
{
    const QString start = qEnvironmentVariable("SPOTIFYCLONE_START");
    if (start.isEmpty())
        return;

    const QString kind = start.section(QLatin1Char(':'), 0, 0);
    const QString argument = start.section(QLatin1Char(':'), 1);
    Navigation *navigation = Navigation::instance();

    if (kind == QLatin1String("home")) {
        emit navigation->openHomeRequested();
    } else if (kind == QLatin1String("search")) {
        if (auto *search = window.findChild<QLineEdit *>(QStringLiteral("GlobalSearch"))) {
            if (argument.isEmpty()) {


                search->setText(QStringLiteral(" "));
                search->clear();
            } else {
                search->setText(argument);
            }
        }
    } else if (kind == QLatin1String("playlist")) {
        emit navigation->openPlaylistRequested(argument.toInt());
    } else if (kind == QLatin1String("album")) {
        emit navigation->openAlbumRequested(argument);
    } else if (kind == QLatin1String("artist")) {
        emit navigation->openArtistRequested(argument);
    } else if (kind == QLatin1String("settings")) {
        emit navigation->openSettingsRequested();
    } else if (kind == QLatin1String("profile")) {
        emit navigation->openProfileRequested();
    } else if (kind == QLatin1String("lyrics")) {
        const Track track = SampleData::instance().tracks().value(0);
        PlayerController::instance()->playTrack(track, SampleData::instance().tracks());
        emit navigation->openLyricsRequested();
    } else if (kind == QLatin1String("queue")) {
        if (auto *panel = window.findChild<NowPlayingPanel *>()) {
            const Track track = SampleData::instance().tracks().value(0);
            PlayerController::instance()->playTrack(track, SampleData::instance().tracks());
            panel->showQueueView();
        }
    } else if (kind == QLatin1String("liked")) {
        if (auto *sidebar = window.findChild<LibrarySidebar *>())
            emit sidebar->openLikedSongsRequested();
    } else if (kind == QLatin1String("fullscreen")) {
        const Track track = SampleData::instance().tracks().value(0);
        PlayerController::instance()->playTrack(track, SampleData::instance().tracks());
        if (auto *bar = window.findChild<PlayerBar *>())
            emit bar->fullscreenRequested();
    }
}

void scheduleDeveloperCapture(QApplication &app, MainWindow &window)
{
    const QString screenshotPath = qEnvironmentVariable("SPOTIFYCLONE_SCREENSHOT");
    const bool dump = !qEnvironmentVariableIsEmpty("SPOTIFYCLONE_DUMP");
    if (screenshotPath.isEmpty() && !dump)
        return;

    if (!qEnvironmentVariableIsEmpty("SPOTIFYCLONE_START"))
        QTimer::singleShot(600, &app, [&window] { applyStartPage(window); });

    const int configuredDelay = qEnvironmentVariableIntValue("SPOTIFYCLONE_CAPTURE_DELAY");
    const int captureDelay = configuredDelay > 0 ? configuredDelay : 1800;
    QTimer::singleShot(captureDelay, &app, [&app, &window, screenshotPath, dump] {
        if (dump) {
            QFile file(QStringLiteral("D:/MusicPlayer/build/geometry.txt"));
            if (file.open(QIODevice::WriteOnly)) {
                std::function<void(QWidget *, int)> walk = [&](QWidget *widget, int depth) {
                    const QString line = QString(depth * 2, QLatin1Char(' '))
                        + widget->metaObject()->className()
                        + (widget->objectName().isEmpty()
                               ? QString()
                               : QLatin1Char('#') + widget->objectName())
                        + QStringLiteral(" geom=%1,%2 %3x%4 visible=%5")
                              .arg(widget->x())
                              .arg(widget->y())
                              .arg(widget->width())
                              .arg(widget->height())
                              .arg(widget->isVisible() ? 1 : 0);
                    file.write(line.toUtf8() + '\n');
                    if (auto *list = qobject_cast<QListWidget *>(widget)) {
                        for (int i = 0; i < list->count(); ++i) {

                            file.write(QString(depth * 2 + 2, QLatin1Char(' ')).toUtf8()
                                       + QByteArrayLiteral("- item: ")
                                       + list->item(i)->data(Qt::UserRole + 1).toString().toUtf8()
                                       + '\n');
                        }
                    }
                    for (QObject *child : widget->children()) {
                        if (auto *childWidget = qobject_cast<QWidget *>(child))
                            walk(childWidget, depth + 1);
                    }
                };
                walk(&window, 0);
            }
        }
        if (!screenshotPath.isEmpty()) {
            const QPixmap pixmap = window.grab();
            const bool saved = pixmap.save(screenshotPath);
            QFile log(screenshotPath + QStringLiteral(".log"));
            if (log.open(QIODevice::WriteOnly))
                log.write(QStringLiteral("size=%1x%2 null=%3 saved=%4\n")
                              .arg(pixmap.width())
                              .arg(pixmap.height())
                              .arg(pixmap.isNull())
                              .arg(saved)
                              .toUtf8());
        }
        app.quit();
    });
}

}

static void registerMoodifyProtocol()
{
#ifdef Q_OS_WIN
    const QString exe = QCoreApplication::applicationFilePath();
    if (exe.isEmpty())
        return;
    const std::wstring command =
        (L"\"" + exe.toStdWString() + L"\" --join \"%1\"");
    HKEY rootKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\moodify", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &rootKey, nullptr) != ERROR_SUCCESS)
        return;
    const auto setDefault = [](HKEY key, const std::wstring &value) {
        RegSetValueExW(key, nullptr, 0, REG_SZ,
                       reinterpret_cast<const BYTE *>(value.c_str()),
                       DWORD((value.size() + 1) * sizeof(wchar_t)));
    };
    setDefault(rootKey, L"URL:Moodify Protocol");
    RegSetValueExW(rootKey, L"URL Protocol", 0, REG_SZ,
                   reinterpret_cast<const BYTE *>(L""), DWORD(sizeof(wchar_t)));
    HKEY commandKey = nullptr;
    if (RegCreateKeyExW(rootKey, L"shell\\open\\command", 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &commandKey, nullptr) == ERROR_SUCCESS) {
        setDefault(commandKey, command);
        RegCloseKey(commandKey);
    }
    RegCloseKey(rootKey);
#endif
}

QString singleInstanceServerName()
{
    QString user = qEnvironmentVariable("USERNAME");
    if (user.isEmpty())
        user = QStringLiteral("user");
    user.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9]")), QStringLiteral("_"));
    return QStringLiteral("moodify-musicplayer-%1").arg(user);
}

bool forwardToRunningInstance(const QString &serverName, const QStringList &arguments)
{
    QLocalSocket socket;
    socket.connectToServer(serverName);
    if (!socket.waitForConnected(250))
        return false;
    const QString payload = arguments.mid(1).join(QLatin1Char('\n'));
    // Always send at least a newline: with no arguments the payload would
    // be empty and the running instance's readyRead might never fire, so
    // a tray-minimized window would not be raised on plain relaunch.
    socket.write(payload.isEmpty() ? QByteArray("\n") : payload.toUtf8());
    socket.waitForBytesWritten(1000);
    socket.disconnectFromServer();
    return true;
}

int main(int argc, char *argv[])
{
    // Rendering/perf: keep full-resolution pixmaps and compress
    // high-frequency pointer events (hover tracking on custom-painted
    // widgets) so animations stay smooth without burning CPU.
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QCoreApplication::setAttribute(Qt::AA_CompressHighFrequencyEvents);

    QApplication app(argc, argv);


    QApplication::setApplicationName(QStringLiteral("MusicPlayer"));
    registerMoodifyProtocol();
    QApplication::setOrganizationName(QStringLiteral("MusicPlayer"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Moodify"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/m.ico")));

    qInstallMessageHandler(fileLogger);

    qRegisterMetaType<Track>("Track");

    if (QStyle *fusion = QStyleFactory::create(QStringLiteral("Fusion")))
        app.setStyle(fusion);
    app.setFont(Theme::font(13));
    app.setStyleSheet(Theme::styleSheet());

    // Single instance: a second Moodify window would have its own player and
    // repeat/shuffle state while both write the same log/settings, which
    // makes settings like Repeat-One look broken (the audible instance is
    // not the one being clicked). Forward this launch to the running
    // instance instead. Automation/screenshot runs and an explicit opt-out
    // may still run multiple instances.
    const bool allowMultipleInstances =
        qEnvironmentVariableIsSet("MOODIFY_ALLOW_MULTIPLE_INSTANCES")
        || qEnvironmentVariableIsSet("SPOTIFYCLONE_SCREENSHOT");
    const QString instanceServerName = singleInstanceServerName();
    if (!allowMultipleInstances
        && forwardToRunningInstance(instanceServerName, QCoreApplication::arguments())) {
        qInfo() << "Forwarded launch to the running Moodify instance";
        return 0;
    }

    MainWindow window;
    window.show();

    QLocalServer *instanceServer = nullptr;
    if (!allowMultipleInstances) {
        instanceServer = new QLocalServer(&app);
        QLocalServer::removeServer(instanceServerName);
        if (instanceServer->listen(instanceServerName)) {
            QObject::connect(instanceServer, &QLocalServer::newConnection, &app,
                    [&instanceServer, &window] {
                        QLocalSocket *socket = instanceServer->nextPendingConnection();
                        if (!socket)
                            return;
                        QObject::connect(socket, &QLocalSocket::readyRead, &window,
                                [socket, &window] {
                                    const QString payload =
                                        QString::fromUtf8(socket->readAll()).trimmed();
                                    window.showNormal();
                                    window.raise();
                                    window.activateWindow();
                                    QStringList forwardedArgs{QStringLiteral("moodify")};
                                    forwardedArgs +=
                                        payload.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                                    qInfo() << "Single instance: received forwarded launch"
                                            << forwardedArgs;
                                    window.handleExternalLaunch(forwardedArgs);
                                    socket->disconnectFromServer();
                                });
                        QObject::connect(socket, &QLocalSocket::disconnected, socket,
                                &QObject::deleteLater);
                    });
        }
    }



    const int devVolume = qEnvironmentVariableIntValue("SPOTIFYCLONE_VOLUME");
    if (devVolume > 0) {
        QTimer::singleShot(700, &app, [devVolume] {
            PlayerController::instance()->setVolume(qBound(0, devVolume, 100));
        });
    }

    scheduleDeveloperCapture(app, window);
    return app.exec();
}
