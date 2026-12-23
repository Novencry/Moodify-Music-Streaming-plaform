#include "MainWindow.h"

#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "BackupService.h"
#include "DiscordRichPresence.h"
#include "LibrarySidebar.h"
#include "LocalLibrary.h"
#include "ModalDialog.h"
#include "Navigation.h"
#include "NotificationService.h"
#include "NowPlayingPanel.h"
#include "PlayerBar.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "Theme.h"
#include "Track.h"
#include "TrackRegistry.h"
#include "UserProfile.h"

#include <QApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QIcon>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLocale>
#include <QTranslator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSettings>
#include <QTimer>
#include <QUrl>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>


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

    const QString logPath = logDir + QStringLiteral("/MusicPlayer.log");
    QFile file(logPath);
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return;
    // Rotate at 5 MiB (single .1 backup) so the log cannot grow without bound.
    if (file.size() > 5 * 1024 * 1024) {
        file.close();
        const QString rotated = logDir + QStringLiteral("/MusicPlayer.log.1");
        QFile::remove(rotated);
        QFile::rename(logPath, rotated);
        if (!file.open(QIODevice::Append | QIODevice::Text))
            return;
    }
    file.write(line.toUtf8());
    file.close();
}

// Opt-in startup phase timings (MOODIFY_PROFILE_TIMING=1): each mark logs
// the elapsed milliseconds since process start to the app log, so cold-start
// regressions and deferral candidates are visible without a profiler.
// Zero-cost when unset (one env lookup at startup).
struct StartupTiming {
    QElapsedTimer timer;
    bool enabled = qEnvironmentVariableIsSet("MOODIFY_PROFILE_TIMING");

    StartupTiming() { timer.start(); }

    void mark(const char *phase) const
    {
        if (enabled)
            qInfo() << "[startup]" << phase << timer.elapsed() << "ms";
    }
};





void applyStartPage()
{
    MainWindow *const window = MainWindow::current();
    if (!window)
        return;
    const QString start = qEnvironmentVariable("SPOTIFYCLONE_START");
    if (start.isEmpty())
        return;

    const QString kind = start.section(QLatin1Char(':'), 0, 0);
    const QString argument = start.section(QLatin1Char(':'), 1);
    Navigation *navigation = Navigation::instance();

    if (kind == QLatin1String("home")) {
        emit navigation->openHomeRequested();
    } else if (kind == QLatin1String("search")) {
        if (auto *search = window->findChild<QLineEdit *>(QStringLiteral("GlobalSearch"))) {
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
        if (!argument.isEmpty()) {
            if (auto *search = window->findChild<QLineEdit *>(QStringLiteral("SettingsSearch")))
                search->setText(argument);
        }
    } else if (kind == QLatin1String("profile")) {
        emit navigation->openProfileRequested();
    } else if (kind == QLatin1String("lyrics")) {
        const Track track = SampleData::instance().tracks().value(0);
        PlayerController::instance()->playTrack(track, SampleData::instance().tracks());
        emit navigation->openLyricsRequested();
    } else if (kind == QLatin1String("queue")) {
        if (auto *panel = window->findChild<NowPlayingPanel *>()) {
            const Track track = SampleData::instance().tracks().value(0);
            PlayerController::instance()->playTrack(track, SampleData::instance().tracks());
            panel->showQueueView();
        }
    } else if (kind == QLatin1String("podcasts")) {
        if (auto *sidebar = window->findChild<LibrarySidebar *>())
            emit sidebar->openPodcastsRequested();
    } else if (kind == QLatin1String("liked")) {
        if (auto *sidebar = window->findChild<LibrarySidebar *>())
            emit sidebar->openLikedSongsRequested();
    } else if (kind == QLatin1String("equalizer") || kind == QLatin1String("eq")) {
        if (auto *bar = window->findChild<PlayerBar *>())
            emit bar->equalizerRequested();
    } else if (kind == QLatin1String("fullscreen")) {
        const Track track = SampleData::instance().tracks().value(0);
        PlayerController::instance()->playTrack(track, SampleData::instance().tracks());
        if (auto *bar = window->findChild<PlayerBar *>())
            emit bar->fullscreenRequested();
    }
}

void scheduleDeveloperCapture(QApplication &app)
{
    const QString screenshotPath = qEnvironmentVariable("SPOTIFYCLONE_SCREENSHOT");
    const bool dump = !qEnvironmentVariableIsEmpty("SPOTIFYCLONE_DUMP");
    if (screenshotPath.isEmpty() && !dump)
        return;

    if (!qEnvironmentVariableIsEmpty("SPOTIFYCLONE_START"))
        QTimer::singleShot(600, &app, [] { applyStartPage(); });

    const int configuredDelay = qEnvironmentVariableIntValue("SPOTIFYCLONE_CAPTURE_DELAY");
    const int captureDelay = configuredDelay > 0 ? configuredDelay : 1800;
    QTimer::singleShot(captureDelay, &app, [&app, screenshotPath, dump] {
        MainWindow *const window = MainWindow::current();
        if (!window) {
            app.quit();
            return;
        }
        if (dump) {
            // SPOTIFYCLONE_DUMP_PATH overrides the output file; the default
            // is geometry.txt in the app-data directory, which works for
            // any build/install location (a checkout-relative path would
            // only exist on the original developer's machine).
            QString dumpPath = qEnvironmentVariable("SPOTIFYCLONE_DUMP_PATH");
            if (dumpPath.isEmpty()) {
                dumpPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                    + QStringLiteral("/geometry.txt");
            }
            QDir().mkpath(QFileInfo(dumpPath).absolutePath());
            QFile file(dumpPath);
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
                walk(window, 0);
            }
        }
        if (!screenshotPath.isEmpty()) {
            const QPixmap pixmap = window->grab();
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

namespace {

// A toast click relaunches the exe with the toast's launch string, which
// embeds the notification id, and ids derive from remote chart data (title
// and artist text). Qt parses every command-line argument (-platform,
// -platformpluginpath, ...), so a hostile id could inject Qt options. When a
// launch carries a notification id, hand Qt only those arguments. Discord
// OAuth callbacks arrive the same way (the discord-<applicationId>
// protocol handler relaunches the exe with the callback URL), so any
// argument with the discord- scheme prefix gets the same treatment,
// whether or not it is a well-formed callback.
std::vector<std::string> sanitizedLaunchArguments(int argc, char *argv[])
{
    const auto isNotificationArg = [](const char *arg) {
        return qstrncmp(arg, kNotificationLaunchPrefix, sizeof(kNotificationLaunchPrefix) - 1)
            == 0;
    };
    const auto isDiscordAuthArg = [](const char *arg) {
        return qstrnicmp(arg, "discord-", 8) == 0;
    };
    const auto isRestrictedArg = [&](const char *arg) {
        return isNotificationArg(arg) || isDiscordAuthArg(arg);
    };
    bool restrictedLaunch = false;
    for (int i = 1; i < argc && !restrictedLaunch; ++i)
        restrictedLaunch = isRestrictedArg(argv[i]);
    if (!restrictedLaunch)
        return {};

    std::vector<std::string> kept{argv[0]};
    for (int i = 1; i < argc; ++i) {
        if (isRestrictedArg(argv[i]))
            kept.emplace_back(argv[i]);
    }
    return kept;
}

// Route a Discord OAuth callback launch argument into the Discord
// service (see DiscordRichPresence::beginAuth).
void handleDiscordAuthLaunchArgument(const QString &arg, DiscordRichPresence *discord)
{
    if (!arg.startsWith(QStringLiteral("discord-"), Qt::CaseInsensitive))
        return;
    discord->completeAuthRedirect(QUrl(arg, QUrl::StrictMode));
}

}

// Processes started by an agent session (Claude Code sets CLAUDECODE) run
// with AppData redirected into the agent's package, which splits SQLite's
// db/-wal/-shm set between two folders and corrupted the real library.
// Such launches, or an explicit MOODIFY_PROFILE, get their own data
// folder, settings key and single-instance pipe.
QString dataProfile()
{
    QString profile = qEnvironmentVariable("MOODIFY_PROFILE");
    if (profile.isEmpty() && qEnvironmentVariableIsSet("CLAUDECODE"))
        profile = QStringLiteral("agent");
    profile.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QString());
    return profile;
}

QString singleInstanceServerName()
{
    QString user = qEnvironmentVariable("USERNAME");
    if (user.isEmpty())
        user = QStringLiteral("user");
    user.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9]")), QStringLiteral("_"));
    const QString profile = dataProfile();
    return profile.isEmpty() ? QStringLiteral("moodify-musicplayer-%1").arg(user)
                             : QStringLiteral("moodify-musicplayer-%1-%2").arg(user, profile);
}

#ifdef Q_OS_WIN
#include <dbghelp.h>
#include <psapi.h>
#ifdef _DEBUG
#include <crtdbg.h>
#endif

// Last-resort crash diagnostics: WER LocalDumps proved unreliable on
// user machines (no dump files materialize), and release builds ship
// without PDBs for external debuggers. This vectored handler captures
// a symbolized stack (when a PDB sits beside the executable, e.g. dev
// builds) into <app-data>/crash-stack.log, then lets the exception
// continue to the normal crash flow. Best-effort only: fixed stack
// buffer, single WriteFile, reentrancy-guarded.
namespace {

void appendStackText(char *buffer, std::size_t capacity, std::size_t &used, const char *text)
{
    const std::size_t len = std::strlen(text);
    if (used + len >= capacity)
        return;
    std::memcpy(buffer + used, text, len);
    used += len;
    buffer[used] = '\0';
}

std::wstring g_crashLogPath;

LONG CALLBACK crashStackHandler(PEXCEPTION_POINTERS info)
{
    static volatile LONG inHandler = 0;
    if (InterlockedExchange(&inHandler, 1) != 0)
        return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    // Breakpoints included: Debug CRT/Qt asserts surface as INT3
    // (0x80000003) long before any AV, and their stack is the diagnosis.
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW
        && code != EXCEPTION_BREAKPOINT) {
        inHandler = 0;
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void *frames[40] = {};
    const USHORT captured = RtlCaptureStackBackTrace(0, 40, frames, nullptr);

    char text[12288];
    std::size_t used = 0;
    text[0] = '\0';
    char line[512];
    std::snprintf(line, sizeof(line), "=== Moodify crash %08lX at %p ===\n", code,
                  info->ExceptionRecord->ExceptionAddress);
    appendStackText(text, sizeof(text), used, line);

    HANDLE process = GetCurrentProcess();
    for (USHORT i = 0; i < captured; ++i) {
        char symbolBuffer[sizeof(SYMBOL_INFO) + 512];
        auto *symbol = reinterpret_cast<SYMBOL_INFO *>(symbolBuffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 512;
        DWORD64 displacement = 0;
        const bool haveSymbol =
            SymFromAddr(process, reinterpret_cast<DWORD64>(frames[i]), &displacement, symbol);
        char modulePath[MAX_PATH] = {};
        const char *moduleName = "?";
        HMODULE moduleHandle = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                   | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(frames[i]), &moduleHandle)
            && GetModuleFileNameA(moduleHandle, modulePath, MAX_PATH) > 0) {
            moduleName = std::strrchr(modulePath, '\\');
            moduleName = moduleName ? moduleName + 1 : modulePath;
        }
        std::snprintf(line, sizeof(line), "  #%02u %p %s!%s+0x%llx\n", i, frames[i],
                      moduleName,
                      haveSymbol ? symbol->Name : "?",
                      haveSymbol ? static_cast<unsigned long long>(displacement) : 0ULL);
        appendStackText(text, sizeof(text), used, line);
    }

    if (!g_crashLogPath.empty()) {
        HANDLE file = CreateFileW(g_crashLogPath.c_str(), FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, text, DWORD(used), &written, nullptr);
            CloseHandle(file);
        }
    }
    inHandler = 0;
    return EXCEPTION_CONTINUE_SEARCH;
}

void installCrashStackHandler()
{
    static bool installed = false;
    if (installed)
        return;
    installed = true;

    wchar_t exePath[MAX_PATH] = {};
    std::wstring searchPath;
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        searchPath = exePath;
        const std::size_t slash = searchPath.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
            searchPath.resize(slash);
    }
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitializeW(GetCurrentProcess(), searchPath.c_str(), TRUE);

    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    g_crashLogPath = dir.toStdWString() + L"/crash-stack.log";
    AddVectoredExceptionHandler(1, crashStackHandler);
#ifdef _DEBUG
    // CRT asserts in Debug builds otherwise vanish into a dialog/debug
    // channel: mirror them into the same crash log (with file/line).
    // _SH_DENYNO: the crash handler reopens this file with CreateFileW
    // while the CRT report handle stays open.
    if (FILE *crtLog = _wfsopen(g_crashLogPath.c_str(), L"a", _SH_DENYNO)) {
        _CrtSetReportFile(_CRT_ASSERT, crtLog);
        _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(_CRT_ERROR, crtLog);
        _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    }
#endif
}

} // namespace
#endif // Q_OS_WIN

int main(int argc, char *argv[])
{
    StartupTiming timing;
    timing.mark("process start");
    // Rendering/perf: compress high-frequency pointer events (hover
    // tracking on custom-painted widgets) so animations stay smooth
    // without burning CPU. (AA_UseHighDpiPixmaps removed: always-on and
    // a no-op warning on Qt 6.8.)
    QCoreApplication::setAttribute(Qt::AA_CompressHighFrequencyEvents);

    // No explicit AppUserModelID: for this unpackaged exe the shell
    // resolves the Quick Settings media-card name from Start Menu
    // shortcut registration (installer-created, or the one-time
    // per-user shortcut MediaControls creates; see
    // ensureStartMenuShortcut). A custom AUMID with no app
    // registration resolves to "Unknown app" instead.

    std::vector<std::string> sanitizedStorage = sanitizedLaunchArguments(argc, argv);
    std::vector<char *> sanitizedArgv;
    if (!sanitizedStorage.empty()) {
        for (std::string &arg : sanitizedStorage)
            sanitizedArgv.push_back(arg.data());
        sanitizedArgv.push_back(nullptr);
        argc = int(sanitizedStorage.size());
        argv = sanitizedArgv.data();
    }

    QApplication app(argc, argv);


    const QString profile = dataProfile();
    QApplication::setApplicationName(profile.isEmpty()
                                         ? QStringLiteral("MusicPlayer")
                                         : QStringLiteral("MusicPlayer-") + profile);
    QApplication::setOrganizationName(QStringLiteral("MusicPlayer"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Moodify"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/m.png")));
#ifdef Q_OS_WIN
    installCrashStackHandler();
#endif

    // Staged backup restore: move verified files into the app-data
    // locations before any singleton opens the live database/settings.
    BackupService::applyPendingRestoreIfAny();

    // UI language (Settings → Display): "" follows Windows. Loaded
    // through Theme so Settings can swap it live later.
    Theme::loadUiLanguage(QSettings().value(QStringLiteral("moodify/language")).toString());

    qInstallMessageHandler(fileLogger);

    qRegisterMetaType<Track>("Track");

    Theme::setFontScale(
        qBound(0.8, QSettings().value(QStringLiteral("moodify/fontScale"), 1.0).toDouble(), 1.6));
    Theme::loadMinimal();
    if (Theme::themeMode() == Theme::ThemeMode::HighContrast)
        Theme::setDarkMode(true);
    Q_INIT_RESOURCE(resources);
    app.setStyle(Theme::createStyle());
    app.setFont(Theme::font(13));
    app.setStyleSheet(Theme::styleSheet());
    // Developer override for screenshot automation (see Theme); else
    // honor a pinned Dark/Light theme mode from the last session so
    // the first paint already matches (Dynamic decides per track).
    if (qEnvironmentVariableIsSet("MOODIFY_FORCE_DARK"))
        Theme::setDarkMode(true);
    else if (qEnvironmentVariableIsSet("MOODIFY_FORCE_LIGHT"))
        Theme::setDarkMode(false);
    else if (Theme::themeMode() == Theme::ThemeMode::Dark)
        Theme::setDarkMode(true);
    else if (Theme::themeMode() == Theme::ThemeMode::Light)
        Theme::setDarkMode(false);
    timing.mark("application + style + stylesheet");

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

    // Early single-instance probe, before anything is constructed: a
    // queued launch that only forwards its arguments to the running
    // instance must not first build the whole Backend/MainWindow (which
    // opened the SQLite library, spawned the DSP audio thread and fed
    // the global thread pools) just to _Exit(0) moments later. Doing
    // that flooded the shared log with interleaved startup lines and
    // ended in "QWaitCondition: Destroyed while threads are still
    // waiting" at process teardown (diagnostics #5). A missing server
    // fails fast on Windows named pipes, so first launches pay no
    // meaningful wait; 250 ms caps a wedged stale pipe.
    if (!allowMultipleInstances) {
        QLocalSocket probe;
        probe.connectToServer(instanceServerName);
        if (probe.waitForConnected(250)) {
            const QString payload =
                QCoreApplication::arguments().mid(1).join(QLatin1Char('\n'));
            // Always send at least a newline so the running instance's
            // readyRead fires and raises its window on plain relaunch.
            probe.write(payload.isEmpty() ? QByteArray("\n") : payload.toUtf8());
            probe.waitForBytesWritten(1000);
            qInfo() << "Forwarded launch to the running Moodify instance";
            std::fflush(nullptr);
            _Exit(0);
        }
    }

    // Explicit service bundle for the widget tree. The remaining
    // singletons still own their instances; this is the migration seam
    // (see AppContext.h and docs/ARCHITECTURE.md).
    const auto markSingleton = [&timing](const char *name) { timing.mark(name); };
    Backend &backend = *Backend::instance();
    markSingleton("Backend::instance");
    PlayerController &playerController = *PlayerController::instance();
    markSingleton("PlayerController::instance");
    Navigation &navigation = *Navigation::instance();
    markSingleton("Navigation::instance");
    ArtworkCache &artworkCache = *ArtworkCache::instance();
    markSingleton("ArtworkCache::instance");
    TrackRegistry &trackRegistry = *TrackRegistry::instance();
    markSingleton("TrackRegistry::instance");
    SampleData &sampleData = SampleData::instance();
    markSingleton("SampleData::instance");
    SavedLibrary &savedLibrary = *SavedLibrary::instance();
    markSingleton("SavedLibrary::instance");
    LocalLibrary &localLibrary = *LocalLibrary::instance();
    markSingleton("LocalLibrary::instance");
    UserProfile &userProfile = *UserProfile::instance();
    markSingleton("UserProfile::instance");
    AppContext context{backend, playerController, navigation, artworkCache, trackRegistry,
                       sampleData, savedLibrary, localLibrary, userProfile};

    auto *window = new MainWindow(context);
    timing.mark("MainWindow constructed");
    window->show();
    timing.mark("window shown");
    QTimer::singleShot(0, &app, [&timing] { timing.mark("first event-loop tick"); });
    if (const QString notice = context.localLibrary.recoveryNotice(); !notice.isEmpty()) {
        QTimer::singleShot(0, &app, [notice] {
            if (MainWindow *current = MainWindow::current())
                ModalDialog::inform(current, QObject::tr("Library repaired"), notice);
        });
    }

    // Fresh launch from a Windows toast click
    // (--notification-id=<base64url id> in our own arguments; the
    // running-app case arrives through the single-instance forwarder below).
    // The referenced item may only appear with the first notification
    // fetch (~3s in), so retry once after it.
    for (const QString &arg : QCoreApplication::arguments()) {
        handleDiscordAuthLaunchArgument(arg, backend.discord());
        const QString notificationId = notificationIdFromLaunchArgument(arg);
        if (notificationId.isEmpty())
            continue;
        QTimer::singleShot(4000, &app, [&app, notificationId] {
            MainWindow *const current = MainWindow::current();
            if (current && !current->activateNotificationById(notificationId)) {
                QTimer::singleShot(3000, &app, [notificationId] {
                    if (MainWindow *retry = MainWindow::current())
                        retry->activateNotificationById(notificationId);
                });
            }
        });
    }

    // The early probe above already established that no other instance
    // is listening, so this process owns the single-instance pipe: set
    // up the forwarding server unconditionally.
    QLocalServer *instanceServer = nullptr;
    if (!allowMultipleInstances) {
        instanceServer = new QLocalServer(&app);
        QLocalServer::removeServer(instanceServerName);
        if (instanceServer->listen(instanceServerName)) {
            QObject::connect(instanceServer, &QLocalServer::newConnection, &app,
                    [&instanceServer, &backend] {
                        QLocalSocket *socket = instanceServer->nextPendingConnection();
                        if (!socket)
                            return;
                        QObject::connect(socket, &QLocalSocket::readyRead, socket,
                                [socket, &backend] {
                                    const QString payload =
                                        QString::fromUtf8(socket->readAll());
                                    MainWindow *const window = MainWindow::current();
                                    if (window)
                                        window->restoreFromTray();
                                    qInfo() << "Single instance: received forwarded launch";
                                    // A Windows toast click forwards
                                    // --notification-id=<base64url id>; open it
                                    // exactly like a bell-row click.
                                    for (const QString &arg :
                                         payload.split(QLatin1Char('\n'),
                                                       Qt::SkipEmptyParts)) {
                                        handleDiscordAuthLaunchArgument(arg.trimmed(),
                                                                      backend.discord());
                                        const QString id =
                                            notificationIdFromLaunchArgument(arg.trimmed());
                                        if (window && !id.isEmpty())
                                            window->activateNotificationById(id);
                                    }
                                    socket->disconnectFromServer();
                                });
                        QObject::connect(socket, &QLocalSocket::disconnected, socket,
                                &QObject::deleteLater);
                    });
        }
    }



    const int devVolume = qEnvironmentVariableIntValue("SPOTIFYCLONE_VOLUME");
    if (devVolume > 0) {
        QTimer::singleShot(700, &app, [&context, devVolume] {
            context.playerController.setVolume(qBound(0, devVolume, 100));
        });
    }

    scheduleDeveloperCapture(app);
    const int exitCode = app.exec();
    delete MainWindow::current();
    return exitCode;
}
