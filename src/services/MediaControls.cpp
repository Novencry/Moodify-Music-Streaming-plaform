#include "MediaControls.h"

#include "ArtworkCache.h"
#include "PlayerController.h"
#include "Theme.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QPixmap>
#include <QSettings>
#include <QStandardPaths>
#include <QWidget>

#ifdef Q_OS_WIN
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <SystemMediaTransportControlsInterop.h>
#include <ShObjIdl_core.h>
#include <windows.h>
#endif

using namespace moodify;

namespace {

// Button actions marshalled from the WinRT handler (which switches on
// the symbolic SMTC button enum) to the GUI thread.
constexpr int kActionPlay = 0;
constexpr int kActionPause = 1;
constexpr int kActionStop = 2;
constexpr int kActionPrevious = 3;
constexpr int kActionNext = 4;
constexpr int kActionFastForward = 5;
constexpr int kActionRewind = 6;
// Shuffle/repeat arrive via their own change-requested events in this
// SDK's SMTC contract, not through ButtonPressed.

#ifdef Q_OS_WIN
// Quick Settings shows the SMTC session's app name from shell app
// registration: for an unpackaged exe that means a Start Menu
// shortcut targeting it (the installer creates one; portable/dev
// runs have none and show "Unknown app"). Create the per-user
// shortcut once, pointing at this exe, unless the installer already
// made one or the user deleted ours (tracked target in QSettings).
void ensureStartMenuShortcut()
{
    const QString exePath = QCoreApplication::applicationFilePath();
    const QString programsDir =
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    const QString userLnk = programsDir + QStringLiteral("/Moodify.lnk");
    const QString commonPrograms =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/Microsoft/Windows/Start Menu/Programs");
    if (QFile::exists(userLnk)
        || QFile::exists(commonPrograms + QStringLiteral("/Moodify.lnk"))
        || QFile::exists(commonPrograms + QStringLiteral("/Moodify/Moodify.lnk"))) {
        return; // installer (or pre-existing) shortcut already registers the name
    }

    QSettings settings;
    const QString createdTarget =
        settings.value(QStringLiteral("moodify/shell/shortcutTarget")).toString();
    if (createdTarget == exePath)
        return; // user deleted the shortcut we created for this exe; respect that

    winrt::com_ptr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link)))) {
        return;
    }
    const std::wstring exeWide = exePath.toStdWString();
    const std::wstring dirWide = QFileInfo(exePath).absolutePath().toStdWString();
    if (FAILED(link->SetPath(exeWide.c_str()))
        || FAILED(link->SetWorkingDirectory(dirWide.c_str()))
        || FAILED(link->SetDescription(L"Moodify"))
        || FAILED(link->SetIconLocation(exeWide.c_str(), 0))) {
        return;
    }
    winrt::com_ptr<IPersistFile> file;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(&file))))
        return;
    const QString nativeLnk = QDir::toNativeSeparators(userLnk);
    if (SUCCEEDED(file->Save(reinterpret_cast<const wchar_t *>(nativeLnk.utf16()), TRUE)))
        settings.setValue(QStringLiteral("moodify/shell/shortcutTarget"), exePath);
}
#endif

} // namespace

#ifdef Q_OS_WIN
struct MediaControls::Impl
{
    // Projected WinRT types have no default constructor; nullptr-init
    // until ensureSession() assigns the HWND-associated instance.
    winrt::Windows::Media::SystemMediaTransportControls smtc{nullptr};
    winrt::event_token buttonToken;
    winrt::event_token positionToken;
    winrt::event_token shuffleToken;
    winrt::event_token repeatToken;
};
#else
struct MediaControls::Impl
{
};
#endif

MediaControls::MediaControls(QObject *parent)
    : QObject(parent)
{
    m_window = qobject_cast<QWidget *>(parent);
    m_player = PlayerController::instance();

    connect(m_player, &PlayerController::trackChanged, this, &MediaControls::onTrackChanged);
    connect(m_player, &PlayerController::playbackStateChanged, this,
            &MediaControls::onPlaybackStateChanged);
    connect(m_player, &PlayerController::positionMillisecondsChanged, this,
            &MediaControls::onPositionMillisecondsChanged);
    connect(m_player, &PlayerController::shuffleChanged, this, &MediaControls::onShuffleChanged);
    connect(m_player, &PlayerController::repeatChanged, this, &MediaControls::onRepeatChanged);
    connect(ArtworkCache::instance(), &ArtworkCache::artworkReady, this,
            &MediaControls::onArtworkReady);

    m_playing = m_player->isPlaying();
    m_shuffle = m_player->shuffleEnabled();
    m_repeatMode = int(m_player->repeatMode());
    if (m_player->hasTrack())
        onTrackChanged(m_player->currentTrack());
}

MediaControls::~MediaControls()
{
#ifdef Q_OS_WIN
    if (m_impl && m_sessionReady) {
        // Revoke before the SMTC object goes away so a late button
        // press cannot invoke into a half-destroyed controller.
        try {
            m_impl->smtc.ButtonPressed(m_impl->buttonToken);
            m_impl->smtc.PlaybackPositionChangeRequested(m_impl->positionToken);
            m_impl->smtc.ShuffleEnabledChangeRequested(m_impl->shuffleToken);
            m_impl->smtc.AutoRepeatModeChangeRequested(m_impl->repeatToken);
        } catch (winrt::hresult_error const &) {
        }
    }
#endif
}

bool MediaControls::ensureSession()
{
    if (m_sessionReady)
        return true;
    // No session to publish until a track exists; creating one early
    // would leave an empty Moodify entry in the media flyout.
    if (m_failed || !m_hasTrack || !m_window)
        return false;

#ifdef Q_OS_WIN
    using namespace winrt::Windows::Media;

    try {
        // Qt/MF may already have initialized COM on the GUI thread;
        // init_apartment then fails with RPC_E_CHANGED_MODE. Either
        // apartment can call the (out-of-process) SMTC object, so
        // proceed regardless.
        static bool apartmentTried = false;
        if (!apartmentTried) {
            apartmentTried = true;
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
            } catch (winrt::hresult_error const &) {
            }
        }

        const HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
        if (!hwnd)
            return false;

        // Register this exe with the shell (Start Menu shortcut) so
        // the Quick Settings media card shows "Moodify" instead of
        // "Unknown app"; best-effort and once-only (see helper).
        ensureStartMenuShortcut();

        auto interop = winrt::get_activation_factory<SystemMediaTransportControls,
                                                     ISystemMediaTransportControlsInterop>();
        void *abiPtr = nullptr;
        winrt::check_hresult(interop->GetForWindow(
            hwnd, winrt::guid_of<::winrt::Windows::Media::ISystemMediaTransportControls>(),
            &abiPtr));

        m_impl = std::make_unique<Impl>();
        m_impl->smtc = SystemMediaTransportControls{
            reinterpret_cast<winrt::impl::abi_t<SystemMediaTransportControls> *>(abiPtr),
            winrt::take_ownership_from_abi};

        auto &smtc = m_impl->smtc;
        smtc.IsEnabled(true);
        smtc.IsPlayEnabled(true);
        smtc.IsPauseEnabled(true);
        smtc.IsStopEnabled(true);
        smtc.IsPreviousEnabled(true);
        smtc.IsNextEnabled(true);
        // Seekability comes from the timeline (UpdateTimelineProperties);
        // shuffle/repeat state is published via ShuffleEnabled /
        // AutoRepeatMode below.

        // Handlers can fire on any apartment thread; marshal the
        // action onto the GUI thread before touching PlayerController.
        m_impl->buttonToken = smtc.ButtonPressed(
            [this](winrt::Windows::Foundation::IInspectable const &,
                   SystemMediaTransportControlsButtonPressedEventArgs const &args) {
                int action = -1;
                switch (args.Button()) {
                case SystemMediaTransportControlsButton::Play: action = kActionPlay; break;
                case SystemMediaTransportControlsButton::Pause: action = kActionPause; break;
                case SystemMediaTransportControlsButton::Stop: action = kActionStop; break;
                case SystemMediaTransportControlsButton::Previous: action = kActionPrevious; break;
                case SystemMediaTransportControlsButton::Next: action = kActionNext; break;
                case SystemMediaTransportControlsButton::FastForward:
                    action = kActionFastForward;
                    break;
                case SystemMediaTransportControlsButton::Rewind: action = kActionRewind; break;
                default: break;
                }
                if (action >= 0)
                    QMetaObject::invokeMethod(this, [this, action] { handleButton(action); },
                                              Qt::QueuedConnection);
            });
        m_impl->positionToken = smtc.PlaybackPositionChangeRequested(
            [this](winrt::Windows::Foundation::IInspectable const &,
                   PlaybackPositionChangeRequestedEventArgs const &args) {
                const qint64 ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      args.RequestedPlaybackPosition())
                                      .count();
                QMetaObject::invokeMethod(this, [this, ms] { handleSeekRequested(ms); },
                                          Qt::QueuedConnection);
            });
        m_impl->shuffleToken = smtc.ShuffleEnabledChangeRequested(
            [this](winrt::Windows::Foundation::IInspectable const &,
                   ShuffleEnabledChangeRequestedEventArgs const &args) {
                const bool requested = args.RequestedShuffleEnabled();
                QMetaObject::invokeMethod(
                    this,
                    [this, requested] {
                        if (m_player && m_shuffle != requested)
                            m_player->toggleShuffle();
                    },
                    Qt::QueuedConnection);
            });
        m_impl->repeatToken = smtc.AutoRepeatModeChangeRequested(
            [this](winrt::Windows::Foundation::IInspectable const &,
                   AutoRepeatModeChangeRequestedEventArgs const &args) {
                // RepeatMode: Off=0, All=1, One=2 (PlaybackQueue.h);
                // MediaPlaybackAutoRepeatMode: None=0, Track=1, List=2.
                int target = 0;
                switch (args.RequestedAutoRepeatMode()) {
                case MediaPlaybackAutoRepeatMode::Track: target = 2; break;
                case MediaPlaybackAutoRepeatMode::List: target = 1; break;
                case MediaPlaybackAutoRepeatMode::None: target = 0; break;
                }
                QMetaObject::invokeMethod(
                    this,
                    [this, target] {
                        // No exact repeat setter on PlayerController:
                        // cycle (Off->One->All->Off) until it matches.
                        for (int i = 0; i < 3 && m_player && m_repeatMode != target; ++i)
                            m_player->cycleRepeat();
                    },
                    Qt::QueuedConnection);
            });

        m_sessionReady = true;
        qInfo() << "Windows media controls (SMTC) enabled";
        updateShuffleRepeat();
        return true;
    } catch (winrt::hresult_error const &error) {
        qWarning() << "Windows media controls unavailable:"
                   << QString::number(static_cast<unsigned>(error.code()), 16);
        disableSession();
        return false;
    }
#else
    return false;
#endif
}

void MediaControls::disableSession()
{
    m_sessionReady = false;
    m_failed = true;
    m_impl.reset();
}

QString MediaControls::thumbnailFileFor(const Track &track)
{
    const QString key = ArtworkCache::keyFor(track);
    QPixmap pixmap = ArtworkCache::instance()->artworkFor(key, 256);
    if (pixmap.isNull())
        pixmap = Theme::coverFor(track, 256);
    if (pixmap.isNull())
        return {};

    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash((key + QLatin1Char('|') + track.title + QLatin1Char('|')
                                  + track.artist)
                                     .toUtf8(),
                                 QCryptographicHash::Sha256)
            .toHex()
            .left(16));
    const QString dirPath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/smtc");
    QDir().mkpath(dirPath);
    const QString path = dirPath + QLatin1Char('/') + hash + QStringLiteral(".png");
    // Re-save when the pixmap itself changes, not only when the path
    // does: the first save for a track is usually the generated
    // placeholder cover, and the real artwork arriving later (same
    // path) must replace it in the Windows media flyout.
    const qint64 pixmapKey = pixmap.cacheKey();
    if (m_thumbnailPath != path || m_thumbnailCacheKey != pixmapKey) {
        if (!pixmap.save(path, "PNG"))
            return {};
        m_thumbnailPath = path;
        m_thumbnailCacheKey = pixmapKey;
    }
    // StorageFile rejects forward-slash paths (ERROR_BAD_PATHNAME).
    return QDir::toNativeSeparators(path);
}

void MediaControls::updateDisplay()
{
    if (!ensureSession())
        return;

#ifdef Q_OS_WIN
    using namespace winrt::Windows::Foundation;
    using namespace winrt::Windows::Media;
    using namespace winrt::Windows::Storage;
    using namespace winrt::Windows::Storage::Streams;

    try {
        const auto updater = m_impl->smtc.DisplayUpdater();
        updater.Type(MediaPlaybackType::Music);
        const auto music = updater.MusicProperties();
        music.Title(winrt::hstring{
            (m_track.title.isEmpty() ? tr("Unknown title") : m_track.title).toStdWString()});
        music.Artist(winrt::hstring{m_track.artist.toStdWString()});
        music.AlbumTitle(winrt::hstring{m_track.album.toStdWString()});

        // Thumbnail is best-effort: a failure here must not lose the
        // title/artist update below.
        const QString thumbPath = thumbnailFileFor(m_track);
        if (!thumbPath.isEmpty()) {
            try {
                const auto file = StorageFile::GetFileFromPathAsync(
                                      winrt::hstring{thumbPath.toStdWString()})
                                      .get();
                const auto stream = file.OpenAsync(FileAccessMode::Read).get();
                updater.Thumbnail(RandomAccessStreamReference::CreateFromStream(stream));
            } catch (winrt::hresult_error const &error) {
                qWarning() << "SMTC thumbnail failed:"
                           << QString::number(static_cast<unsigned>(error.code()), 16);
            }
        }
        updater.Update();
    } catch (winrt::hresult_error const &error) {
        qWarning() << "SMTC display update failed:"
                   << QString::number(static_cast<unsigned>(error.code()), 16)
                   << error.message();
        disableSession();
    }
#endif
}

void MediaControls::updateStatus()
{
    if (!ensureSession())
        return;

#ifdef Q_OS_WIN
    using namespace winrt::Windows::Media;

    try {
        m_impl->smtc.PlaybackStatus(m_hasTrack
                                        ? (m_playing ? MediaPlaybackStatus::Playing
                                                     : MediaPlaybackStatus::Paused)
                                        : MediaPlaybackStatus::Stopped);
        m_impl->smtc.IsNextEnabled(true);
        m_impl->smtc.IsPreviousEnabled(true);
    } catch (winrt::hresult_error const &) {
        disableSession();
    }
#endif
    updateTimeline(true);
}

void MediaControls::updateTimeline(bool force)
{
    if (!ensureSession() || !m_hasTrack)
        return;

#ifdef Q_OS_WIN
    // Position ticks arrive every 250ms; the flyout extrapolates from
    // the last position while Playing, so 1s updates are plenty.
    if (!force && m_positionMs == m_lastTimelinePositionMs
        && m_durationMs == m_lastTimelineDurationMs)
        return;
    if (!force && qAbs(m_positionMs - m_lastTimelinePositionMs) < 1000
        && m_durationMs == m_lastTimelineDurationMs)
        return;

    using namespace winrt::Windows::Foundation;
    using namespace winrt::Windows::Media;

    try {
        SystemMediaTransportControlsTimelineProperties timeline;
        timeline.StartTime(TimeSpan{std::chrono::milliseconds{0}});
        timeline.EndTime(TimeSpan{std::chrono::milliseconds{qMax(0, m_durationMs)}});
        timeline.MinSeekTime(TimeSpan{std::chrono::milliseconds{0}});
        timeline.MaxSeekTime(TimeSpan{std::chrono::milliseconds{qMax(0, m_durationMs)}});
        timeline.Position(TimeSpan{
            std::chrono::milliseconds{qMax(0, m_positionMs)}});
        m_impl->smtc.UpdateTimelineProperties(timeline);
        m_lastTimelinePositionMs = m_positionMs;
        m_lastTimelineDurationMs = m_durationMs;
    } catch (winrt::hresult_error const &) {
        disableSession();
    }
#endif
}

void MediaControls::updateShuffleRepeat()
{
    if (!m_sessionReady)
        return;

#ifdef Q_OS_WIN
    using namespace winrt::Windows::Media;

    try {
        m_impl->smtc.ShuffleEnabled(m_shuffle);
        // RepeatMode: Off=0, All=1, One=2 (PlaybackQueue.h).
        m_impl->smtc.AutoRepeatMode(m_repeatMode == 2 ? MediaPlaybackAutoRepeatMode::Track
                                    : m_repeatMode == 1 ? MediaPlaybackAutoRepeatMode::List
                                                        : MediaPlaybackAutoRepeatMode::None);
    } catch (winrt::hresult_error const &) {
        disableSession();
    }
#endif
}

void MediaControls::handleButton(int button)
{
    if (!m_player)
        return;

    switch (button) {
    case kActionPlay:
        if (!m_playing)
            m_player->togglePlay();
        break;
    case kActionPause:
    case kActionStop:
        if (m_playing)
            m_player->togglePlay();
        break;
    case kActionPrevious:
        m_player->previous();
        break;
    case kActionNext:
        m_player->next();
        break;
    case kActionFastForward:
        m_player->seekTo(qMin(m_durationMs / 1000, m_positionMs / 1000 + 10));
        break;
    case kActionRewind:
        m_player->seekTo(qMax(0, m_positionMs / 1000 - 10));
        break;
    default:
        break;
    }
}

void MediaControls::handleSeekRequested(qint64 positionMs)
{
    if (m_player)
        m_player->seekTo(int(qMax(qint64(0), positionMs) / 1000));
}

void MediaControls::onTrackChanged(const Track &track)
{
    m_track = track;
    m_hasTrack = !track.title.isEmpty() || !track.artist.isEmpty() || !track.id.isEmpty();
    m_positionMs = 0;
    m_durationMs = track.durationSec * 1000;
    m_lastTimelinePositionMs = -1;
    m_lastTimelineDurationMs = -1;
    if (m_hasTrack) {
        updateDisplay();
        updateStatus();
    } else if (m_sessionReady) {
        updateStatus();
    }
}

void MediaControls::onPlaybackStateChanged(bool playing)
{
    m_playing = playing;
    if (m_hasTrack)
        updateStatus();
}

void MediaControls::onPositionMillisecondsChanged(int positionMs, int durationMs)
{
    m_positionMs = positionMs;
    if (durationMs > 0)
        m_durationMs = durationMs;
    updateTimeline(false);
}

void MediaControls::onShuffleChanged(bool enabled)
{
    m_shuffle = enabled;
    updateShuffleRepeat();
}

void MediaControls::onRepeatChanged(int mode)
{
    m_repeatMode = mode;
    updateShuffleRepeat();
}

void MediaControls::onArtworkReady(const QString &key)
{
    // Artwork finished loading after the track changed: refresh the
    // flyout thumbnail (other display fields are unchanged).
    if (m_hasTrack && key == ArtworkCache::keyFor(m_track))
        updateDisplay();
}
