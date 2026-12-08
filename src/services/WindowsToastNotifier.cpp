#include "WindowsToastNotifier.h"

#include "ArtworkCache.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPixmap>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#ifdef Q_OS_WIN
// Defines the COM GUID variables (incl. PKEY_AppUserModel_ID from
// <propkey.h>) in this TU.
#define INITGUID
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>
#include <ShObjIdl_core.h>
#include <propkey.h>
#include <windows.h>
#endif

namespace moodify {
namespace {

// AppUserModelID the Start Menu shortcut carries and the toast
// notifier is created with. The shortcut's description ("Moodify")
// is what Windows displays, so the toast is attributed to Moodify
// (see the no-explicit-AUMID note in main.cpp — that concerns the
// process/taskbar identity, which this does not change).
constexpr const wchar_t *kAppUserModelId = L"Novencry.Moodify";

QString xmlEscape(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        switch (ch.unicode()) {
        case '&': out += QStringLiteral("&amp;"); break;
        case '<': out += QStringLiteral("&lt;"); break;
        case '>': out += QStringLiteral("&gt;"); break;
        case '"': out += QStringLiteral("&quot;"); break;
        case '\'': out += QStringLiteral("&apos;"); break;
        case '\n':
        case '\r': out += QLatin1Char(' '); break;
        default: out += ch; break;
        }
    }
    return out;
}

#ifdef Q_OS_WIN
void initApartmentOnce()
{
    static bool tried = false;
    if (tried)
        return;
    tried = true;
    // Qt/MF may already have initialized COM on the GUI thread; either
    // apartment can call the toast APIs, so proceed regardless (same
    // pattern as MediaControls' SMTC setup).
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (winrt::hresult_error const &) {
    }
}

// Sets PKEY_AppUserModel_ID on a shell link and commits it. The
// caller saves the link afterwards.
bool applyAppUserModelId(IShellLinkW *link)
{
    winrt::com_ptr<IPropertyStore> store;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(&store))))
        return false;

    PROPVARIANT current{};
    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &current))) {
        const bool same =
            current.vt == VT_LPWSTR && current.pwszVal != nullptr
            && wcscmp(current.pwszVal, kAppUserModelId) == 0;
        PropVariantClear(&current);
        if (same)
            return true;
    }

    PROPVARIANT value{};
    value.vt = VT_LPWSTR;
    value.pwszVal = _wcsdup(kAppUserModelId);
    if (!value.pwszVal)
        return false;
    const HRESULT setHr = store->SetValue(PKEY_AppUserModel_ID, value);
    const HRESULT commitHr = SUCCEEDED(setHr) ? store->Commit() : setHr;
    PropVariantClear(&value);
    return SUCCEEDED(commitHr);
}

winrt::com_ptr<IShellLinkW> makeShellLink()
{
    winrt::com_ptr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link))))
        return nullptr;
    return link;
}

bool saveShellLink(IShellLinkW *link, const QString &path)
{
    winrt::com_ptr<IPersistFile> file;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(&file))))
        return false;
    const QString native = QDir::toNativeSeparators(path);
    return SUCCEEDED(file->Save(reinterpret_cast<const wchar_t *>(native.utf16()),
                                TRUE));
}

bool loadShellLink(IShellLinkW *link, const QString &path)
{
    winrt::com_ptr<IPersistFile> file;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(&file))))
        return false;
    const QString native = QDir::toNativeSeparators(path);
    return SUCCEEDED(file->Load(reinterpret_cast<const wchar_t *>(native.utf16()),
                                STGM_READ));
}
#endif

} // namespace

WindowsToastNotifier::WindowsToastNotifier(QObject *parent)
    : QObject(parent)
{
    connect(ArtworkCache::instance(), &ArtworkCache::artworkReady, this,
            [this](const QString &key) { onArtworkReady(key); });
}

void WindowsToastNotifier::show(const NotificationItem &item)
{
    if (m_failed || item.id.isEmpty())
        return;
    if (item.artworkUrl.isEmpty()) {
        showNow(item, QString());
        return;
    }

    const QString key = QStringLiteral("notification:%1").arg(item.id);
    const QPixmap cached = ArtworkCache::instance()->artworkFor(key, 256);
    if (!cached.isNull()) {
        showNow(item, saveArtFile(key, cached));
        return;
    }

    // Wait briefly for the cover art; fall back to a text-only toast
    // rather than delay the pop-up indefinitely.
    m_pendingArt.insert(key, item);
    ArtworkCache::instance()->requestArtwork(key, item.artworkUrl);
    QTimer::singleShot(2500, this, [this, key] {
        const auto it = m_pendingArt.find(key);
        if (it == m_pendingArt.end())
            return;
        const NotificationItem pending = it.value();
        m_pendingArt.remove(key);
        showNow(pending, QString());
    });
}

void WindowsToastNotifier::onArtworkReady(const QString &key)
{
    const auto it = m_pendingArt.find(key);
    if (it == m_pendingArt.end())
        return;
    const NotificationItem item = it.value();
    m_pendingArt.remove(key);

    const QPixmap pixmap = ArtworkCache::instance()->artworkFor(key, 256);
    showNow(item, pixmap.isNull() ? QString() : saveArtFile(key, pixmap));
}

QString WindowsToastNotifier::saveArtFile(const QString &key, const QPixmap &pixmap)
{
    const QString hash = QString::fromLatin1(
                             QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256)
                                 .toHex()
                                 .left(16));
    const QString dirPath =
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/notifications");
    QDir().mkpath(dirPath);
    const QString path = dirPath + QLatin1Char('/') + hash + QStringLiteral(".png");
    if (!pixmap.save(path, "PNG"))
        return {};
    return QDir::toNativeSeparators(path);
}

bool WindowsToastNotifier::ensureRegistered()
{
#ifdef Q_OS_WIN
    if (m_registered)
        return true;
    initApartmentOnce();

    const QString exePath = QCoreApplication::applicationFilePath();
    const QString programsDir =
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    const QString commonPrograms =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/Microsoft/Windows/Start Menu/Programs");
    const QString userLnk = programsDir + QStringLiteral("/Moodify.lnk");
    const QStringList candidates = {
        userLnk,
        commonPrograms + QStringLiteral("/Moodify/Moodify.lnk"),
        commonPrograms + QStringLiteral("/Moodify.lnk"),
    };

    // Existing shortcut (ours or the installer's): stamp the
    // AppUserModelID onto it in place. The installer's copy lives
    // under ProgramData and may not be writable; saving then fails
    // and we fall through to a per-user shortcut below.
    for (const QString &candidate : candidates) {
        if (!QFile::exists(candidate))
            continue;
        auto link = makeShellLink();
        if (link && loadShellLink(link.get(), candidate)
            && applyAppUserModelId(link.get()) && saveShellLink(link.get(), candidate)) {
            m_registered = true;
            return true;
        }
        break; // found one but could not stamp it; create ours below
    }

    // No usable shortcut: create the per-user one (same file and
    // deleted-by-user tracking as MediaControls' shortcut), this
    // time with the AppUserModelID property set.
    QSettings settings;
    const QString createdTarget =
        settings.value(QStringLiteral("moodify/shell/shortcutTarget")).toString();
    const bool anyExists = QFile::exists(userLnk)
                           || QFile::exists(commonPrograms + QStringLiteral("/Moodify/Moodify.lnk"))
                           || QFile::exists(commonPrograms + QStringLiteral("/Moodify.lnk"));
    if (anyExists || createdTarget == exePath)
        return false; // theirs exists but unstamppable, or user deleted ours

    auto link = makeShellLink();
    if (!link)
        return false;
    const std::wstring exeWide = exePath.toStdWString();
    const std::wstring dirWide = QFileInfo(exePath).absolutePath().toStdWString();
    if (FAILED(link->SetPath(exeWide.c_str()))
        || FAILED(link->SetWorkingDirectory(dirWide.c_str()))
        || FAILED(link->SetDescription(L"Moodify"))
        || FAILED(link->SetIconLocation(exeWide.c_str(), 0))
        || !applyAppUserModelId(link.get())
        || !saveShellLink(link.get(), userLnk)) {
        return false;
    }
    settings.setValue(QStringLiteral("moodify/shell/shortcutTarget"), exePath);
    m_registered = true;
    return true;
#else
    return false;
#endif
}

void WindowsToastNotifier::showNow(const NotificationItem &item, const QString &artFilePath)
{
#ifdef Q_OS_WIN
    if (m_failed)
        return;
    if (!ensureRegistered()) {
        qWarning() << "Windows toast: app not registered (Start Menu shortcut), skipping";
        return;
    }
    initApartmentOnce();

    const bool silent =
        QSettings().value(QStringLiteral("moodify/notifications/silent"), true).toBool();

    // Percent-encode the id: chart ids can contain spaces
    // ("chart1:artist | title"), and the launch string becomes
    // command-line arguments — unencoded, it splits on the spaces
    // and activation-by-id in main.cpp never matches. main.cpp
    // percent-decodes on both the fresh-launch and forwarded paths.
    const QString launchId = QString::fromUtf8(
        QUrl::toPercentEncoding(item.id).constData());
    QString xml = QStringLiteral(
        "<toast launch=\"--notification-id=%1\">"
        "<visual><binding template=\"ToastGeneric\">"
        "<text>%2</text><text>%3</text>")
                      .arg(xmlEscape(launchId), xmlEscape(item.title),
                           xmlEscape(item.subtitle));
    if (!artFilePath.isEmpty()) {
        xml += QStringLiteral("<image placement=\"appLogoOverride\" src=\"%1\"/>")
                   .arg(xmlEscape(QUrl::fromLocalFile(artFilePath).toString()));
    }
    xml += QStringLiteral("</binding></visual>");
    if (silent)
        xml += QStringLiteral("<audio silent=\"true\"/>");
    xml += QStringLiteral("</toast>");

    try {
        winrt::Windows::Data::Xml::Dom::XmlDocument document;
        document.LoadXml(winrt::hstring{xml.toStdWString()});
        const auto notifier =
            winrt::Windows::UI::Notifications::ToastNotificationManager::CreateToastNotifier(
                winrt::hstring{kAppUserModelId});
        notifier.Show(winrt::Windows::UI::Notifications::ToastNotification{document});
    } catch (winrt::hresult_error const &error) {
        qWarning() << "Windows toast failed:"
                   << QString::number(static_cast<unsigned>(error.code()), 16)
                   << error.message();
        m_failed = true;
    }
#else
    Q_UNUSED(item);
    Q_UNUSED(artFilePath);
#endif
}

} // namespace moodify
