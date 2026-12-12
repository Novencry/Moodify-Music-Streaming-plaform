// MoodifyUpdater: the single-file Moodify installer/updater/uninstaller.
//
// One standalone native EXE (no Qt, no PowerShell, no sidecar scripts).
// A build-time packer (pack_payload.cpp) appends the compressed
// Moodify+Qt payload to a copy of this binary; the result is the
// release asset users run. Spotify-style flow:
//
//   * Fresh install / manual update: run the EXE. It closes a running
//     Moodify natively (WM_CLOSE, then TerminateProcess as a fallback,
//     scoped to the install folder by full image path), swaps the
//     files, creates shortcuts/registry entries, installs a companion
//     copy of itself as <install>\MoodifyUpdater.exe, and relaunches
//     Moodify.
//   * In-app update: Moodify downloads this EXE from GitHub Releases
//     and launches it with --install-dir/--from-app. Same apply flow.
//   * Companion update: the installed MoodifyUpdater.exe --check-update
//     asks GitHub for the latest release, downloads the new updater to
//     %TEMP% and hands off to that copy (which applies and relaunches).
//   * Uninstall: <install>\MoodifyUpdater.exe --uninstall removes the
//     installed files, shortcuts and registry keys. AppData (library,
//     settings, downloads, downloaded helpers) is kept, like the old
//     NSIS uninstaller.
//
// Helpers (yt-dlp/FFmpeg) are deliberately NOT shipped in this EXE and
// never replaced or killed: an existing copy (install folder, the
// updater-managed %LOCALAPPDATA%\Moodify\tools, or PATH) is left alone,
// which also removes the old "ffmpeg.exe is locked" failure. Only when
// no usable copy exists does the updater download the pinned,
// hash-verified builds from tools.lock.json into the tools folder.
//
// Everything is logged to %TEMP%\MoodifyUpdater.log.

#include "update_archive.h"

#include <shlobj.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <commctrl.h>
#include <shobjidl.h>

#include <atomic>
#include <algorithm>
#include <cwchar>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "Bcrypt.lib")
#pragma comment(lib, "Cabinet.lib")
#pragma comment(lib, "Winhttp.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "Comctl32.lib")

namespace {

constexpr int kExitOk = 0;
constexpr int kExitFailed = 1;
constexpr int kExitUpToDate = 2;
constexpr int kExitDownloadFailed = 3;

const wchar_t *kDefaultRepo = L"Novencry/Moodify-Music-Streaming-plaform";

struct Options {
    std::wstring installDir;
    std::wstring applyFrom;
    std::wstring repo;
    bool uninstall = false;
    bool checkUpdate = false;
    bool noLaunch = false;
    bool noTools = false;
    bool noShortcuts = false;
    bool noRegistry = false;
    bool quiet = false;
    bool fromApp = false;
};

struct FileEntry {
    std::wstring relPath;
    uint64_t offset = 0;
    uint64_t storedSize = 0;
    uint64_t rawSize = 0;
    std::string sha256;
    int flags = 0; // 1 = run from staging, do not install (VC++ redist)
};

struct ToolEntry {
    std::wstring name;
    std::string url;
    std::string sha256;    // direct file hash, or exe hash for zip tools
    bool fromZip = false;
    std::string zipSha256; // zip tools only
};

struct Manifest {
    std::string version;
    std::vector<FileEntry> files;
    std::vector<ToolEntry> tools;
};

// --- small helpers -----------------------------------------------------------

std::wstring toWide(const std::string &s)
{
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string toNarrow(const std::wstring &s)
{
    if (s.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                      nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                            out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring lowerCopy(std::wstring s)
{
    for (wchar_t &c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

// Lowercased, backslash-only, no trailing separator (except drive root).
std::wstring normalizePath(std::wstring p)
{
    for (wchar_t &c : p)
        if (c == L'/')
            c = L'\\';
    p = lowerCopy(std::move(p));
    while (p.size() > 3 && p.back() == L'\\')
        p.pop_back();
    return p;
}

bool isUnderDir(const std::wstring &path, const std::wstring &dir)
{
    const std::wstring p = normalizePath(path);
    std::wstring d = normalizePath(dir);
    if (d.empty() || d.back() != L'\\')
        d.push_back(L'\\');
    return p.size() > d.size() && p.compare(0, d.size(), d) == 0;
}

std::wstring selfExePath()
{
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return n ? std::wstring(buf, n) : std::wstring{};
}

std::wstring envPath(const wchar_t *name)
{
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
    if (n == 0 || n >= std::size(buf))
        return {};
    return std::wstring(buf, n);
}

std::wstring toolsDirPath()
{
    const std::wstring local = envPath(L"LOCALAPPDATA");
    return local.empty() ? std::wstring{} : local + L"\\Moodify\\tools";
}

bool fileExistsW(const std::wstring &path)
{
    return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring baseNameW(const std::wstring &path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

bool createParentDirs(const std::wstring &filePath)
{
    std::wstring dir = filePath;
    const size_t pos = dir.find_last_of(L"\\/");
    if (pos == std::wstring::npos)
        return true;
    dir = dir.substr(0, pos);
    std::wstring current;
    size_t start = 0;
    if (dir.size() > 2 && dir[1] == L':') {
        current = dir.substr(0, 2);
        start = 2;
    }
    while (start <= dir.size()) {
        const size_t slash = dir.find_first_of(L"\\/", start);
        const std::wstring part = slash == std::wstring::npos
                                      ? dir.substr(start)
                                      : dir.substr(start, slash - start);
        if (!part.empty() && part != L".") {
            current += (current.empty() || current.back() == L'\\' || current.back() == L'/'
                            ? L"" : L"\\");
            current += part;
            CreateDirectoryW(current.c_str(), nullptr);
        }
        if (slash == std::wstring::npos)
            break;
        start = slash + 1;
    }
    return true;
}

bool removeTree(const std::wstring &path)
{
    WIN32_FIND_DATAW fd{};
    const std::wstring pattern = path + L"\\*.*";
    HANDLE find = FindFirstFileW(pattern.c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) {
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(path.c_str());
        RemoveDirectoryW(path.c_str());
        return true;
    }
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        const std::wstring child = path + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            removeTree(child);
        } else {
            SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(child.c_str());
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    return RemoveDirectoryW(path.c_str()) == TRUE;
}

bool readExactAt(HANDLE file, uint64_t offset, uint8_t *buf, size_t size)
{
    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(offset);
    if (SetFilePointerEx(file, pos, nullptr, FILE_BEGIN) != TRUE)
        return false;
    size_t done = 0;
    while (done < size) {
        DWORD n = 0;
        const DWORD want = static_cast<DWORD>(
            (size - done) > 64u * 1024u * 1024u ? 64u * 1024u * 1024u : (size - done));
        if (ReadFile(file, buf + done, want, &n, nullptr) != TRUE || n == 0)
            return false;
        done += n;
    }
    return true;
}

bool writeAllTo(HANDLE file, const uint8_t *data, size_t size)
{
    size_t done = 0;
    while (done < size) {
        DWORD n = 0;
        const DWORD want = static_cast<DWORD>(
            (size - done) > 64u * 1024u * 1024u ? 64u * 1024u * 1024u : (size - done));
        if (WriteFile(file, data + done, want, &n, nullptr) != TRUE || n == 0)
            return false;
        done += n;
    }
    return true;
}

bool writeFileBytes(const std::wstring &path, const uint8_t *data, size_t size)
{
    createParentDirs(path);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const bool ok = writeAllTo(file, data, size);
    CloseHandle(file);
    return ok;
}

std::wstring findOnPath(const wchar_t *name)
{
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = SearchPathW(nullptr, name, nullptr,
                                static_cast<DWORD>(std::size(buf)), buf, nullptr);
    return n ? std::wstring(buf, n) : std::wstring{};
}

std::wstring quote(const std::wstring &s)
{
    return L"\"" + s + L"\"";
}

// Returns the child exit code, (DWORD)-1 when it could not be started
// or was killed on timeout, or (DWORD)-2 when detachOnTimeout let a
// still-running child keep going in the background (used for the VC++
// redistributable: killing its bootstrapper orphans the real installer
// mid-transaction, letting it finish is safer).
DWORD runAndWait(const std::wstring &cmdline, DWORD timeoutMs, bool detachOnTimeout = false)
{
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdline;
    if (CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &si, &pi) != TRUE)
        return static_cast<DWORD>(-1);
    const DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
    DWORD code = static_cast<DWORD>(-1);
    if (wait == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &code);
    } else if (detachOnTimeout) {
        code = static_cast<DWORD>(-2);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

// --- logging / progress ------------------------------------------------------

std::mutex g_mutex;
std::wstring g_status;
int g_percent = 0;
std::wstring g_errorText;
HWND g_window = nullptr;
constexpr UINT WM_APP_PROGRESS = WM_APP + 1;
constexpr UINT WM_APP_DONE = WM_APP + 2;

void logMsg(const std::wstring &msg)
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32];
    swprintf_s(stamp, L"[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);
    const std::wstring line = std::wstring(stamp) + msg + L"\r\n";
    OutputDebugStringW(line.c_str());
    const std::wstring temp = envPath(L"TEMP");
    if (!temp.empty()) {
        HANDLE file = CreateFileW((temp + L"\\MoodifyUpdater.log").c_str(),
                                  FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            const std::string narrowLine = toNarrow(line);
            DWORD written = 0;
            WriteFile(file, narrowLine.data(), static_cast<DWORD>(narrowLine.size()),
                      &written, nullptr);
            CloseHandle(file);
        }
    }
}

void setStatus(const std::wstring &text, int percent = -1)
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status = text;
        if (percent >= 0)
            g_percent = percent;
    }
    if (g_window)
        PostMessageW(g_window, WM_APP_PROGRESS, 0, 0);
}

void setError(const std::wstring &text)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_errorText = text;
}

// --- registry ----------------------------------------------------------------

std::wstring registryReadString(HKEY root, const wchar_t *subKey, const wchar_t *value)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return {};
    wchar_t buf[MAX_PATH * 2];
    DWORD size = sizeof(buf);
    DWORD type = 0;
    const LSTATUS st = RegQueryValueExW(key, value, nullptr, &type, reinterpret_cast<BYTE *>(buf),
                                        &size);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
        return {};
    return std::wstring(buf, size / sizeof(wchar_t));
}

bool registryWriteString(HKEY root, const wchar_t *subKey, const wchar_t *value,
                         const std::wstring &data)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr)
        != ERROR_SUCCESS)
        return false;
    const LSTATUS st = RegSetValueExW(key, value, 0, REG_SZ,
                                      reinterpret_cast<const BYTE *>(data.c_str()),
                                      static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

// True when the VC++ 2015-2022 x64 runtime is already registered, so
// the bundled redistributable (a ~24 MB run-then-discard payload entry)
// can be skipped entirely instead of installing over itself.
bool vcRuntimeInstalled()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64", 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD value = 0;
    DWORD size = sizeof(value);
    DWORD type = 0;
    const LSTATUS st = RegQueryValueExW(key, L"Installed", nullptr, &type,
                                        reinterpret_cast<BYTE *>(&value), &size);
    RegCloseKey(key);
    return st == ERROR_SUCCESS && type == REG_DWORD && value != 0;
}

// --- manifest ----------------------------------------------------------------

std::vector<std::string> splitTabs(const std::string &line)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        const size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            out.push_back(line.substr(start));
            break;
        }
        out.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return out;
}

bool loadManifest(const std::wstring &exePath, Manifest &manifest, std::wstring &error)
{
    HANDLE file = CreateFileW(exePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"Cannot open updater file: " + exePath;
        return false;
    }
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) != TRUE || size.QuadPart < static_cast<LONGLONG>(upd::kFooterSize)) {
        error = L"This copy of MoodifyUpdater.exe has no update payload "
                L"(it looks like a plain build, not a packaged release).";
        CloseHandle(file);
        return false;
    }
    upd::Footer footer{};
    const bool footerOk = readExactAt(file, static_cast<uint64_t>(size.QuadPart) - upd::kFooterSize,
                                      reinterpret_cast<uint8_t *>(&footer), sizeof(footer))
                          && memcmp(footer.magic, upd::kArchiveMagic, 8) == 0
                          && memcmp(footer.tailMagic, upd::kArchiveMagic, 8) == 0
                          && footer.footerSize == upd::kFooterSize
                          && footer.formatVersion == upd::kFormatVersion;
    if (!footerOk) {
        error = L"This copy of MoodifyUpdater.exe has no update payload "
                L"(it looks like a plain build, not a packaged release).";
        CloseHandle(file);
        return false;
    }
    if (footer.manifestOffset > static_cast<uint64_t>(size.QuadPart)
        || footer.manifestSize > static_cast<uint64_t>(size.QuadPart)
        || footer.manifestOffset + footer.manifestSize
               > static_cast<uint64_t>(size.QuadPart) - upd::kFooterSize) {
        error = L"The update payload in this file is damaged.";
        CloseHandle(file);
        return false;
    }
    std::string text(footer.manifestSize, '\0');
    if (!readExactAt(file, footer.manifestOffset,
                     reinterpret_cast<uint8_t *>(text.data()), text.size())) {
        error = L"Cannot read the update manifest.";
        CloseHandle(file);
        return false;
    }
    CloseHandle(file);

    size_t pos = 0;
    bool sawEnd = false;
    while (pos < text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, (nl == std::string::npos ? text.size() : nl) - pos);
        pos = nl == std::string::npos ? text.size() : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.empty())
            continue;
        const std::vector<std::string> f = splitTabs(line);
        if (f.empty())
            continue;
        if (f[0] == "V" && f.size() >= 2) {
            manifest.version = f[1];
        } else if (f[0] == "F" && f.size() >= 7) {
            FileEntry entry;
            entry.relPath = toWide(f[1]);
            entry.offset = std::stoull(f[2]);
            entry.storedSize = std::stoull(f[3]);
            entry.rawSize = std::stoull(f[4]);
            entry.sha256 = f[5];
            entry.flags = std::stoi(f[6]);
            manifest.files.push_back(std::move(entry));
        } else if (f[0] == "T" && f.size() >= 4) {
            ToolEntry tool;
            tool.name = toWide(f[1]);
            tool.url = f[2];
            tool.sha256 = f[3];
            manifest.tools.push_back(std::move(tool));
        } else if (f[0] == "Z" && f.size() >= 5) {
            ToolEntry tool;
            tool.name = toWide(f[1]);
            tool.url = f[2];
            tool.zipSha256 = f[3];
            tool.sha256 = f[4];
            tool.fromZip = true;
            manifest.tools.push_back(std::move(tool));
        } else if (f[0] == "END") {
            sawEnd = true;
        }
    }
    if (!sawEnd || manifest.files.empty()) {
        error = L"The update manifest is incomplete.";
        return false;
    }
    return true;
}

// --- HTTP (WinHTTP) ----------------------------------------------------------

struct HttpGet {
    HINTERNET session = nullptr;
    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;
    bool ok = false;
    ~HttpGet()
    {
        if (request) WinHttpCloseHandle(request);
        if (connect) WinHttpCloseHandle(connect);
        if (session) WinHttpCloseHandle(session);
    }
};

HttpGet openGet(const std::string &urlNarrow, const wchar_t *userAgent,
                const wchar_t *extraHeaders)
{
    HttpGet http;
    const std::wstring url = toWide(urlNarrow);
    wchar_t host[512];
    wchar_t path[4096];
    wchar_t extra[1024];
    wchar_t scheme[32];
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));
    parts.lpszScheme = scheme;
    parts.dwSchemeLength = static_cast<DWORD>(std::size(scheme));
    if (WinHttpCrackUrl(url.c_str(), 0, 0, &parts) != TRUE)
        return http;
    http.session = WinHttpOpen(userAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!http.session)
        return http;
    WinHttpSetTimeouts(http.session, 15000, 30000, 30000, 120000);
    http.connect = WinHttpConnect(http.session, host, parts.nPort, 0);
    if (!http.connect)
        return http;
    std::wstring fullPath = std::wstring(path, parts.dwUrlPathLength)
                            + std::wstring(extra, parts.dwExtraInfoLength);
    const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    http.request = WinHttpOpenRequest(http.connect, L"GET", fullPath.c_str(), nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!http.request)
        return http;
    if (extraHeaders && *extraHeaders)
        WinHttpAddRequestHeaders(http.request, extraHeaders, -1, WINHTTP_ADDREQ_FLAG_ADD);
    http.ok = WinHttpSendRequest(http.request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) == TRUE
              && WinHttpReceiveResponse(http.request, nullptr) == TRUE;
    if (http.ok) {
        DWORD status = 0;
        DWORD len = sizeof(status);
        WinHttpQueryHeaders(http.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                            WINHTTP_NO_HEADER_INDEX);
        http.ok = status >= 200 && status < 300;
    }
    return http;
}

bool downloadToFile(const std::string &url, const std::wstring &dest)
{
    createParentDirs(dest);
    HttpGet http = openGet(url, L"MoodifyUpdater/1", L"");
    if (!http.ok)
        return false;
    HANDLE file = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    bool ok = true;
    std::vector<uint8_t> buffer(256 * 1024);
    DWORD available = 0;
    while (ok && WinHttpQueryDataAvailable(http.request, &available) == TRUE && available > 0) {
        DWORD read = 0;
        if (available > buffer.size())
            available = static_cast<DWORD>(buffer.size());
        if (WinHttpReadData(http.request, buffer.data(), available, &read) != TRUE || read == 0)
            ok = false;
        else if (!writeAllTo(file, buffer.data(), read))
            ok = false;
    }
    CloseHandle(file);
    if (!ok)
        DeleteFileW(dest.c_str());
    return ok;
}

bool downloadText(const std::string &url, const wchar_t *userAgent,
                  const wchar_t *extraHeaders, std::string &out)
{
    HttpGet http = openGet(url, userAgent, extraHeaders);
    if (!http.ok)
        return false;
    out.clear();
    std::vector<char> buffer(64 * 1024);
    DWORD available = 0;
    while (WinHttpQueryDataAvailable(http.request, &available) == TRUE && available > 0) {
        DWORD read = 0;
        if (available > buffer.size())
            available = static_cast<DWORD>(buffer.size());
        if (WinHttpReadData(http.request, buffer.data(), available, &read) != TRUE || read == 0)
            return false;
        out.append(buffer.data(), read);
    }
    return true;
}

// Tiny JSON scraping for the GitHub API (tag_name / asset URL / digest).
bool jsonStringValueAfter(const std::string &json, const std::string &key, size_t from,
                          std::string &value, size_t &valueEndPos)
{
    const size_t keyPos = json.find(key, from);
    if (keyPos == std::string::npos)
        return false;
    const size_t colon = json.find(':', keyPos + key.size());
    if (colon == std::string::npos)
        return false;
    const size_t open = json.find('"', colon);
    if (open == std::string::npos)
        return false;
    const size_t close = json.find('"', open + 1);
    if (close == std::string::npos)
        return false;
    value = json.substr(open + 1, close - open - 1);
    valueEndPos = close;
    return true;
}

std::vector<int> versionParts(const std::string &v)
{
    std::vector<int> out;
    size_t i = 0;
    if (i < v.size() && (v[i] == 'v' || v[i] == 'V'))
        ++i;
    while (i < v.size() && ((v[i] >= '0' && v[i] <= '9') || v[i] == '.')) {
        if (v[i] == '.') {
            ++i;
            continue;
        }
        int n = 0;
        while (i < v.size() && v[i] >= '0' && v[i] <= '9') {
            n = n * 10 + (v[i] - '0');
            ++i;
        }
        out.push_back(n);
    }
    while (out.size() < 3)
        out.push_back(0);
    return out;
}

bool isNewer(const std::string &candidate, const std::string &current)
{
    const auto a = versionParts(candidate);
    const auto b = versionParts(current);
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i])
            return a[i] > b[i];
    }
    return false;
}

// --- close Moodify (native, no PowerShell) -----------------------------------

struct WindowFinder {
    DWORD pid;
    std::vector<HWND> windows;
};

BOOL CALLBACK enumWindowProc(HWND hwnd, LPARAM param)
{
    auto *finder = reinterpret_cast<WindowFinder *>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == finder->pid)
        finder->windows.push_back(hwnd);
    return TRUE;
}

void closeMoodify(const std::wstring &installDir)
{
    const DWORD selfPid = GetCurrentProcessId();
    struct Target {
        DWORD pid;
        HANDLE handle;
    };
    std::vector<Target> targets;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        logMsg(L"closeMoodify: snapshot failed");
        return;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == selfPid
                || _wcsicmp(entry.szExeFile, L"Moodify.exe") != 0)
                continue;
            HANDLE handle = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE
                                            | PROCESS_QUERY_LIMITED_INFORMATION,
                                        FALSE, entry.th32ProcessID);
            if (!handle)
                continue;
            wchar_t image[MAX_PATH * 2];
            DWORD imageLen = static_cast<DWORD>(std::size(image));
            const bool scoped = QueryFullProcessImageNameW(handle, 0, image, &imageLen) == TRUE
                                && isUnderDir(image, installDir);
            if (!installDir.empty() && !scoped) {
                logMsg(std::wstring(L"closeMoodify: leaving Moodify.exe pid ")
                       + std::to_wstring(entry.th32ProcessID) + L" alone (different folder)");
                CloseHandle(handle);
                continue;
            }
            targets.push_back({entry.th32ProcessID, handle});
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    if (targets.empty()) {
        logMsg(L"closeMoodify: Moodify.exe is not running from the install folder");
        return;
    }
    logMsg(L"closeMoodify: asking " + std::to_wstring(targets.size())
           + L" Moodify process(es) to close");
    for (const Target &t : targets) {
        WindowFinder finder{t.pid, {}};
        EnumWindows(enumWindowProc, reinterpret_cast<LPARAM>(&finder));
        for (HWND hwnd : finder.windows)
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        if (finder.windows.empty())
            logMsg(L"closeMoodify: no window for pid " + std::to_wstring(t.pid)
                   + L" (tray/orphan?)");
    }
    const ULONGLONG deadline = GetTickCount64() + 6000;
    std::vector<bool> alive(targets.size(), true);
    while (GetTickCount64() < deadline) {
        bool any = false;
        for (size_t i = 0; i < targets.size(); ++i) {
            if (alive[i] && WaitForSingleObject(targets[i].handle, 0) == WAIT_OBJECT_0)
                alive[i] = false;
            any = any || alive[i];
        }
        if (!any)
            break;
        Sleep(200);
    }
    for (size_t i = 0; i < targets.size(); ++i) {
        if (alive[i]) {
            logMsg(L"closeMoodify: forcing pid " + std::to_wstring(targets[i].pid) + L" closed");
            TerminateProcess(targets[i].handle, 1);
            WaitForSingleObject(targets[i].handle, 3000);
        }
        CloseHandle(targets[i].handle);
    }
    Sleep(300); // let the OS release image locks
}

// --- install dir resolution ----------------------------------------------------

std::wstring resolveInstallDir(const Options &opts)
{
    if (!opts.installDir.empty())
        return opts.installDir;
    const std::wstring fromReg = registryReadString(HKEY_CURRENT_USER, L"Software\\Moodify",
                                                    L"InstallLocation");
    if (!fromReg.empty())
        return fromReg;
    const std::wstring local = envPath(L"LOCALAPPDATA");
    return local.empty() ? std::wstring{} : local + L"\\Programs\\Moodify";
}

std::wstring sourceExePath(const Options &opts)
{
    return opts.applyFrom.empty() ? selfExePath() : opts.applyFrom;
}

// --- helper tools (download only when missing) --------------------------------

bool findFileRecursive(const std::wstring &dir, const wchar_t *name,
                       const wchar_t *preferSegment, std::wstring &out)
{
    std::vector<std::wstring> stack{dir};
    std::wstring fallback;
    while (!stack.empty()) {
        const std::wstring current = stack.back();
        stack.pop_back();
        WIN32_FIND_DATAW fd{};
        HANDLE find = FindFirstFileW((current + L"\\*.*").c_str(), &fd);
        if (find == INVALID_HANDLE_VALUE)
            continue;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                continue;
            const std::wstring child = current + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                stack.push_back(child);
            } else if (_wcsicmp(fd.cFileName, name) == 0) {
                if (preferSegment && normalizePath(child).find(normalizePath(preferSegment))
                                       != std::wstring::npos) {
                    out = child;
                    FindClose(find);
                    return true;
                }
                if (fallback.empty())
                    fallback = child;
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    if (!fallback.empty()) {
        out = fallback;
        return true;
    }
    return false;
}

bool moveWithRetry(const std::wstring &src, const std::wstring &dest)
{
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (MoveFileExW(src.c_str(), dest.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) == TRUE)
            return true;
        Sleep(250);
    }
    return false;
}

bool hashMatches(const std::wstring &path, const std::string &expectedHex)
{
    std::string actual;
    return upd::sha256FileHex(path, actual) && upd::equalHex(actual, expectedHex);
}

// Mirrors the app's own resolution order (env, tools folder, PATH,
// legacy install folder): a usable copy anywhere means no download.
bool helperAlreadyUsable(const ToolEntry &tool, const std::wstring &installDir,
                         const std::wstring &toolsDir)
{
    const wchar_t *envName = _wcsicmp(tool.name.c_str(), L"ffmpeg.exe") == 0 ? L"FFMPEG_PATH"
                                                                             : L"YTDLP_PATH";
    const std::wstring fromEnv = envPath(envName);
    // envPath reads process env vars via GetEnvironmentVariableW.
    if (!fromEnv.empty() && fileExistsW(fromEnv))
        return true;
    const std::wstring managed = toolsDir + L"\\" + tool.name;
    if (fileExistsW(managed) && (tool.sha256.empty() || hashMatches(managed, tool.sha256)))
        return true;
    if (fileExistsW(installDir + L"\\" + tool.name))
        return true; // legacy shipped copy; the app still finds it
    if (!findOnPath(tool.name.c_str()).empty())
        return true;
    return false;
}

void ensureOneTool(const ToolEntry &tool, const std::wstring &installDir,
                   const std::wstring &toolsDir)
{
    if (helperAlreadyUsable(tool, installDir, toolsDir)) {
        logMsg(L"tools: " + tool.name + L" already available, leaving it alone");
        return;
    }
    setStatus(L"Downloading " + tool.name + L" (one-time)…", 96);
    CreateDirectoryW(toolsDir.c_str(), nullptr);
    const std::wstring dest = toolsDir + L"\\" + tool.name;
    const std::wstring work = toolsDir + L"\\.dl-" + std::to_wstring(GetCurrentProcessId());
    if (tool.fromZip) {
        const std::wstring zipPath = work + L".zip";
        if (!downloadToFile(tool.url, zipPath) || !hashMatches(zipPath, tool.zipSha256)) {
            logMsg(L"tools: FFmpeg archive download failed verification; playback still works");
            DeleteFileW(zipPath.c_str());
            return;
        }
        const std::wstring tarExe = findOnPath(L"tar.exe");
        const std::wstring extractDir = work + L"-extract";
        removeTree(extractDir);
        CreateDirectoryW(extractDir.c_str(), nullptr);
        bool extracted = false;
        if (!tarExe.empty()) {
            const std::wstring cmdline = quote(tarExe) + L" -xf " + quote(zipPath) + L" -C "
                                         + quote(extractDir);
            extracted = runAndWait(cmdline, 240000) == 0;
        }
        std::wstring exeFound;
        if (extracted)
            findFileRecursive(extractDir, tool.name.c_str(), L"\\bin\\", exeFound);
        if (exeFound.empty() || !hashMatches(exeFound, tool.sha256)) {
            logMsg(L"tools: FFmpeg extraction failed verification; playback still works "
                   L"via any copy on PATH");
        } else if (moveWithRetry(exeFound, dest)) {
            logMsg(L"tools: installed " + tool.name + L" to " + dest);
        } else {
            logMsg(L"tools: could not place " + tool.name + L" (locked?)");
        }
        removeTree(extractDir);
        DeleteFileW(zipPath.c_str());
        return;
    }
    if (!downloadToFile(tool.url, work) || !hashMatches(work, tool.sha256)) {
        logMsg(L"tools: " + tool.name + L" download failed verification; skipping");
        DeleteFileW(work.c_str());
        return;
    }
    if (moveWithRetry(work, dest))
        logMsg(L"tools: installed " + tool.name + L" to " + dest);
    else {
        logMsg(L"tools: could not place " + tool.name + L" (locked?)");
        DeleteFileW(work.c_str());
    }
}

void ensureTools(const Manifest &manifest, const std::wstring &installDir)
{
    const std::wstring toolsDir = toolsDirPath();
    if (toolsDir.empty())
        return;
    for (const ToolEntry &tool : manifest.tools)
        ensureOneTool(tool, installDir, toolsDir);
}

// --- shortcuts + registry -------------------------------------------------------

bool createShortcut(const std::wstring &lnkPath, const std::wstring &target,
                    const std::wstring &args, const std::wstring &workingDir)
{
    createParentDirs(lnkPath);
    IShellLinkW *link = nullptr;
    if (CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                         IID_IShellLinkW, reinterpret_cast<void **>(&link)) != S_OK)
        return false;
    link->SetPath(target.c_str());
    if (!args.empty())
        link->SetArguments(args.c_str());
    link->SetWorkingDirectory(workingDir.c_str());
    link->SetIconLocation(target.c_str(), 0);
    IPersistFile *persist = nullptr;
    bool ok = link->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&persist)) == S_OK;
    if (ok)
        ok = persist->Save(lnkPath.c_str(), TRUE) == S_OK;
    if (persist)
        persist->Release();
    link->Release();
    return ok;
}

std::wstring knownFolder(int csidl)
{
    wchar_t buf[MAX_PATH * 2];
    return SHGetFolderPathW(nullptr, csidl, nullptr, 0, buf) == S_OK ? buf : std::wstring{};
}

void installExtras(const Manifest &manifest, const std::wstring &srcExe,
                   const std::wstring &installDir, const Options &opts)
{
    // Companion copy for future in-app / --check-update runs.
    const std::wstring companion = installDir + L"\\MoodifyUpdater.exe";
    if (normalizePath(srcExe) != normalizePath(companion)) {
        createParentDirs(companion);
        DeleteFileW(companion.c_str());
        if (CopyFileW(srcExe.c_str(), companion.c_str(), FALSE) != TRUE)
            logMsg(L"extras: could not install companion MoodifyUpdater.exe");
        else
            logMsg(L"extras: installed companion updater");
    }
    if (!opts.noShortcuts) {
        const std::wstring appExe = installDir + L"\\Moodify.exe";
        const std::wstring desktop = knownFolder(CSIDL_DESKTOP);
        const std::wstring programs = knownFolder(CSIDL_PROGRAMS);
        if (!desktop.empty())
            createShortcut(desktop + L"\\Moodify.lnk", appExe, L"", installDir);
        if (!programs.empty()) {
            createShortcut(programs + L"\\Moodify\\Moodify.lnk", appExe, L"", installDir);
            createShortcut(programs + L"\\Moodify\\Uninstall Moodify.lnk", companion,
                           L"--uninstall", installDir);
        }
    }
    if (!opts.noRegistry) {
        registryWriteString(HKEY_CURRENT_USER, L"Software\\Moodify", L"InstallLocation",
                            installDir);
        registryWriteString(HKEY_CURRENT_USER, L"Software\\Moodify", L"Version",
                            toWide(manifest.version));
        const wchar_t *uninst = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Moodify";
        registryWriteString(HKEY_CURRENT_USER, uninst, L"DisplayName", L"Moodify");
        registryWriteString(HKEY_CURRENT_USER, uninst, L"DisplayVersion",
                            toWide(manifest.version));
        registryWriteString(HKEY_CURRENT_USER, uninst, L"Publisher", L"Moodify");
        registryWriteString(HKEY_CURRENT_USER, uninst, L"DisplayIcon",
                            installDir + L"\\Moodify.exe");
        registryWriteString(HKEY_CURRENT_USER, uninst, L"UninstallString",
                            quote(companion) + L" --uninstall");
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, uninst, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                            &key, nullptr) == ERROR_SUCCESS) {
            const DWORD one = 1;
            RegSetValueExW(key, L"NoModify", 0, REG_DWORD,
                           reinterpret_cast<const BYTE *>(&one), sizeof(one));
            RegSetValueExW(key, L"NoRepair", 0, REG_DWORD,
                           reinterpret_cast<const BYTE *>(&one), sizeof(one));
            RegCloseKey(key);
        }
    }
}

void deleteShortcuts()
{
    const std::wstring desktop = knownFolder(CSIDL_DESKTOP);
    const std::wstring programs = knownFolder(CSIDL_PROGRAMS);
    if (!desktop.empty())
        DeleteFileW((desktop + L"\\Moodify.lnk").c_str());
    if (!programs.empty()) {
        DeleteFileW((programs + L"\\Moodify\\Moodify.lnk").c_str());
        DeleteFileW((programs + L"\\Moodify\\Uninstall Moodify.lnk").c_str());
        RemoveDirectoryW((programs + L"\\Moodify").c_str());
    }
}

void deleteRegistry()
{
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Moodify");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Moodify");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\discord-1471077862894207160");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\moodify");
}

// --- apply (install/update) ------------------------------------------------------

bool extractAndSwap(const Manifest &manifest, const std::wstring &srcExe,
                    const std::wstring &installDir)
{
    HANDLE source = CreateFileW(srcExe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (source == INVALID_HANDLE_VALUE) {
        setError(L"Cannot open the update payload.");
        return false;
    }
    const std::wstring staging = installDir + L"\\.moodify-update";
    removeTree(staging);
    if (CreateDirectoryW(staging.c_str(), nullptr) != TRUE && GetLastError() != ERROR_ALREADY_EXISTS) {
        setError(L"Cannot create the staging folder in the install folder.");
        CloseHandle(source);
        return false;
    }
    uint64_t totalRaw = 0;
    for (const FileEntry &e : manifest.files)
        totalRaw += e.rawSize;
    uint64_t doneRaw = 0;
    auto fail = [&](const std::wstring &message) {
        setError(message);
        CloseHandle(source);
        removeTree(staging);
        return false;
    };
    for (const FileEntry &entry : manifest.files) {
        const int pct = totalRaw ? static_cast<int>(5 + 60 * doneRaw / totalRaw) : 5;
        setStatus(L"Preparing update…", pct);
        std::vector<uint8_t> stored(static_cast<size_t>(entry.storedSize));
        if (entry.storedSize > 0
            && !readExactAt(source, entry.offset, stored.data(), stored.size()))
            return fail(L"The update payload is damaged (cannot read a file).");
        std::vector<uint8_t> raw;
        if (!upd::decompressLzms(stored.data(), stored.size(),
                                 static_cast<size_t>(entry.rawSize), raw))
            return fail(L"The update payload is damaged (cannot unpack a file).");
        if (!upd::equalHex(upd::sha256Hex(raw.data(), raw.size()), entry.sha256))
            return fail(L"The update payload failed its integrity check.");
        const std::wstring staged = staging + L"\\" + entry.relPath;
        if (!writeFileBytes(staged, raw.data(), raw.size()))
            return fail(L"Cannot write updates to the install folder.");
        doneRaw += entry.rawSize;
    }
    CloseHandle(source);

    // Run-then-discard entries (VC++ redistributable). Skipped when the
    // runtime is already registered; otherwise given a generous window
    // and NEVER killed on timeout (detached instead — see runAndWait).
    for (const FileEntry &entry : manifest.files) {
        if (entry.flags != 1)
            continue;
        if (vcRuntimeInstalled()) {
            logMsg(L"apply: VC++ runtime already installed, skipping redistributable");
            continue;
        }
        setStatus(L"Installing the VC++ runtime…", 70);
        const DWORD code = runAndWait(quote(staging + L"\\" + entry.relPath)
                                          + L" /quiet /norestart",
                                      600000, true);
        if (code == static_cast<DWORD>(-2))
            logMsg(L"apply: redistributable still installing in the background");
        else
            logMsg(L"apply: redistributable exit code " + std::to_wstring(code));
    }

    // Swap installs in, Moodify.exe last so a failed swap leaves a
    // runnable old build behind.
    std::vector<const FileEntry *> ordered;
    for (const FileEntry &e : manifest.files)
        if (e.flags == 0 && e.relPath != L"Moodify.exe")
            ordered.push_back(&e);
    for (const FileEntry &e : manifest.files)
        if (e.flags == 0 && e.relPath == L"Moodify.exe")
            ordered.push_back(&e);

    const uint64_t swapTotal = ordered.size();
    uint64_t swapDone = 0;
    for (const FileEntry *entry : ordered) {
        setStatus(L"Updating Moodify…",
                  swapTotal ? 65 + static_cast<int>(30 * swapDone / swapTotal) : 65);
        const std::wstring staged = staging + L"\\" + entry->relPath;
        const std::wstring dest = installDir + L"\\" + entry->relPath;
        const std::wstring backup = dest + L".moodify-old";
        createParentDirs(dest);
        bool swapped = false;
        for (int attempt = 0; attempt < 40 && !swapped; ++attempt) {
            DeleteFileW(backup.c_str());
            const bool hadDest = fileExistsW(dest);
            bool backedUp = false;
            if (hadDest) {
                backedUp = MoveFileExW(dest.c_str(), backup.c_str(), 0) == TRUE;
                if (!backedUp) {
                    Sleep(250);
                    continue;
                }
            }
            if (MoveFileExW(staged.c_str(), dest.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) == TRUE) {
                swapped = true;
            } else {
                if (backedUp)
                    MoveFileExW(backup.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING);
                Sleep(250);
            }
        }
        if (!swapped) {
            removeTree(staging);
            setError(L"Cannot replace " + entry->relPath
                     + L" in the install folder. Close Moodify completely "
                       L"(including the tray icon) and run the updater again.");
            return false;
        }
        ++swapDone;
        (void)swapDone;
    }

    // Clean up .moodify-old backups.
    for (const FileEntry *entry : ordered) {
        const std::wstring backup = installDir + L"\\" + entry->relPath + L".moodify-old";
        if (!fileExistsW(backup))
            continue;
        bool removed = false;
        for (int attempt = 0; attempt < 10 && !removed; ++attempt) {
            removed = DeleteFileW(backup.c_str()) == TRUE;
            if (!removed)
                Sleep(100);
        }
        if (!removed)
            MoveFileExW(backup.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    removeTree(staging);
    return true;
}

void scheduleSelfDeleteIfTemp()
{
    const std::wstring temp = envPath(L"TEMP");
    const std::wstring self = selfExePath();
    if (!temp.empty() && isUnderDir(self, temp)) {
        MoveFileExW(self.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        logMsg(L"cleanup: scheduled temp updater copy for deletion at reboot");
    }
}

bool launchMoodify(const std::wstring &installDir)
{
    const std::wstring exe = installDir + L"\\Moodify.exe";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmdline = quote(exe);
    if (CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE,
                       CREATE_NEW_PROCESS_GROUP, nullptr, installDir.c_str(), &si, &pi) != TRUE)
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

int applyMode(const Options &opts, const Manifest &manifest)
{
    const std::wstring installDir = resolveInstallDir(opts);
    if (installDir.empty()) {
        setError(L"Cannot find where Moodify is installed.");
        return kExitFailed;
    }
    setStatus(L"Closing Moodify…", 2);
    closeMoodify(installDir);
    createParentDirs(installDir + L"\\Moodify.exe");
    setStatus(L"Updating Moodify…", 5);
    if (!extractAndSwap(manifest, sourceExePath(opts), installDir))
        return kExitFailed;
    setStatus(L"Finishing up…", 95);
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    installExtras(manifest, sourceExePath(opts), installDir, opts);
    if (hr == S_OK || hr == S_FALSE)
        CoUninitialize();
    if (!opts.noTools)
        ensureTools(manifest, installDir);
    scheduleSelfDeleteIfTemp();
    if (!opts.noLaunch) {
        setStatus(L"Reopening Moodify…", 100);
        if (!launchMoodify(installDir))
            logMsg(L"apply: could not relaunch Moodify.exe");
    }
    logMsg(L"apply: done");
    return kExitOk;
}

int uninstallMode(const Options &opts, const Manifest &manifest)
{
    const std::wstring installDir = resolveInstallDir(opts);
    if (installDir.empty()) {
        setError(L"Cannot find where Moodify is installed.");
        return kExitFailed;
    }
    setStatus(L"Closing Moodify…", 5);
    closeMoodify(installDir);
    setStatus(L"Removing Moodify…", 30);
    // Installed payload files (run-entries were never installed).
    std::vector<std::wstring> dirs;
    for (const FileEntry &entry : manifest.files) {
        if (entry.flags != 0)
            continue;
        DeleteFileW((installDir + L"\\" + entry.relPath).c_str());
        const size_t slash = entry.relPath.find_last_of(L'\\');
        if (slash != std::wstring::npos)
            dirs.push_back(installDir + L"\\" + entry.relPath.substr(0, slash));
    }
    // Legacy loose helpers from NSIS-era installs, and the companion.
    DeleteFileW((installDir + L"\\ffmpeg.exe").c_str());
    DeleteFileW((installDir + L"\\yt-dlp.exe").c_str());
    DeleteFileW((installDir + L"\\Uninstall.exe").c_str());
    std::sort(dirs.begin(), dirs.end(),
              [](const std::wstring &a, const std::wstring &b) { return a.size() > b.size(); });
    dirs.erase(std::unique(dirs.begin(), dirs.end()), dirs.end());
    for (const std::wstring &dir : dirs)
        RemoveDirectoryW(dir.c_str()); // only succeeds when empty
    // This running copy cannot delete itself; schedule it. The installed
    // companion (same name, different process lifetime) is deleted too.
    const std::wstring companion = installDir + L"\\MoodifyUpdater.exe";
    const std::wstring self = selfExePath();
    if (normalizePath(self) == normalizePath(companion)) {
        MoveFileExW(self.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    } else {
        DeleteFileW(companion.c_str());
        scheduleSelfDeleteIfTemp();
    }
    RemoveDirectoryW(installDir.c_str()); // only when nothing else remains
    if (!opts.noShortcuts) {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        deleteShortcuts();
        if (hr == S_OK || hr == S_FALSE)
            CoUninitialize();
    }
    if (!opts.noRegistry)
        deleteRegistry();
    logMsg(L"uninstall: done (AppData library/settings/tools kept)");
    return kExitOk;
}

// --- --check-update (companion mode) -------------------------------------------

int checkUpdateMode(const Options &opts)
{
    const std::wstring installDir = resolveInstallDir(opts);
    std::string current = toNarrow(registryReadString(
        HKEY_CURRENT_USER, L"Software\\Moodify", L"Version"));
    if (current.empty())
        current = toNarrow(registryReadString(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Moodify",
            L"DisplayVersion"));
    if (current.empty())
        current = "0.0.0";
    std::wstring repo = opts.repo;
    if (repo.empty())
        repo = registryReadString(HKEY_CURRENT_USER, L"Software\\MusicPlayer\\MusicPlayer",
                                  L"moodify/updateRepo");
    if (repo.empty())
        repo = kDefaultRepo;

    setStatus(L"Checking for updates…", 10);
    const std::string apiUrl = "https://api.github.com/repos/" + toNarrow(repo)
                               + "/releases/latest";
    std::string json;
    if (!downloadText(apiUrl, L"MoodifyUpdater/1",
                      L"Accept: application/vnd.github+json\r\n", json)) {
        setError(L"Could not reach GitHub to check for updates.");
        return kExitDownloadFailed;
    }
    std::string tag;
    size_t endPos = 0;
    if (!jsonStringValueAfter(json, "\"tag_name\"", 0, tag, endPos) || tag.empty()) {
        setError(L"The latest release has no version tag.");
        return kExitDownloadFailed;
    }
    if (!isNewer(tag, current)) {
        setStatus(L"Moodify is up to date (v" + toWide(current) + L").", 100);
        logMsg(L"check-update: up to date (v" + toWide(current) + L")");
        return kExitUpToDate;
    }
    // Find the MoodifyUpdater.exe asset and its download URL + digest.
    std::string downloadUrl;
    std::string digest;
    size_t searchFrom = 0;
    while (true) {
        const size_t namePos = json.find("\"MoodifyUpdater.exe\"", searchFrom);
        if (namePos == std::string::npos)
            break;
        size_t urlEnd = 0;
        if (jsonStringValueAfter(json, "\"browser_download_url\"", namePos, downloadUrl, urlEnd)) {
            const size_t nextAsset = json.find("\"name\"", namePos + 1);
            const size_t bound = nextAsset == std::string::npos ? json.size() : nextAsset;
            std::string digestValue;
            size_t digestEnd = 0;
            if (jsonStringValueAfter(json, "\"digest\"", namePos, digestValue, digestEnd)
                && digestEnd <= bound && digestValue.rfind("sha256:", 0) == 0)
                digest = digestValue.substr(7);
            break;
        }
        searchFrom = namePos + 1;
    }
    if (downloadUrl.empty()) {
        setError(L"Moodify " + toWide(tag) + L" has no updater asset.");
        return kExitDownloadFailed;
    }
    const std::wstring temp = envPath(L"TEMP");
    if (temp.empty()) {
        setError(L"Cannot find the temp folder.");
        return kExitDownloadFailed;
    }
    const std::wstring stagedExe = temp + L"\\MoodifyUpdater-" + toWide(tag) + L".exe";
    setStatus(L"Downloading Moodify " + toWide(tag) + L"…", 40);
    DeleteFileW(stagedExe.c_str());
    if (!downloadToFile(downloadUrl, stagedExe)) {
        setError(L"The update download failed.");
        return kExitDownloadFailed;
    }
    if (!digest.empty() && !hashMatches(stagedExe, digest)) {
        DeleteFileW(stagedExe.c_str());
        setError(L"The update failed its integrity check.");
        return kExitDownloadFailed;
    }
    setStatus(L"Updating… Moodify will reopen automatically.", 90);
    const std::wstring cmdline = quote(stagedExe) + L" --install-dir " + quote(installDir)
                                 + L" --from-app";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdline;
    if (CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       temp.c_str(), &si, &pi) != TRUE) {
        setError(L"Could not start the downloaded updater.");
        return kExitDownloadFailed;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    logMsg(L"check-update: handed off to " + stagedExe);
    return kExitOk;
}

int dispatch(const Options &opts)
{
    if (opts.checkUpdate)
        return checkUpdateMode(opts);
    Manifest manifest;
    std::wstring error;
    if (!loadManifest(sourceExePath(opts), manifest, error)) {
        setError(error);
        logMsg(L"manifest: " + error);
        return kExitFailed;
    }
    logMsg(L"manifest: version " + toWide(manifest.version) + L", "
           + std::to_wstring(manifest.files.size()) + L" files, "
           + std::to_wstring(manifest.tools.size()) + L" tool pin(s)");
    if (opts.uninstall)
        return uninstallMode(opts, manifest);
    return applyMode(opts, manifest);
}

// --- GUI shell -------------------------------------------------------------------

HWND g_statusText = nullptr;
HWND g_progress = nullptr;
std::atomic<bool> g_working{false};
int g_exitCode = kExitFailed;
const wchar_t *kWindowClass = L"MoodifyUpdaterWindow";

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE: {
        g_statusText = CreateWindowW(L"STATIC", L"Working…", WS_CHILD | WS_VISIBLE,
                                     16, 14, 408, 64, hwnd, nullptr, nullptr, nullptr);
        g_progress = CreateWindowW(PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                                   16, 90, 408, 18, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(g_statusText, WM_SETFONT,
                     reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return 0;
    }
    case WM_APP_PROGRESS: {
        std::wstring status;
        int percent = 0;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            status = g_status;
            percent = g_percent;
        }
        if (g_statusText)
            SetWindowTextW(g_statusText, status.c_str());
        if (g_progress)
            SendMessageW(g_progress, PBM_SETPOS, static_cast<WPARAM>(percent), 0);
        return 0;
    }
    case WM_APP_DONE: {
        g_exitCode = static_cast<int>(wParam);
        g_working = false;
        if (g_exitCode == kExitUpToDate) {
            std::lock_guard<std::mutex> lock(g_mutex);
            MessageBoxW(hwnd, g_status.c_str(), L"Moodify Updater",
                        MB_OK | MB_ICONINFORMATION);
        } else if (g_exitCode != kExitOk) {
            std::wstring text;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                text = g_errorText.empty() ? g_status : g_errorText;
            }
            MessageBoxW(hwnd, text.c_str(), L"Moodify Updater", MB_OK | MB_ICONERROR);
        }
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_CLOSE:
        if (g_working)
            return 0; // ignore while updating
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// --- args --------------------------------------------------------------------------

Options parseOptions(int argc, wchar_t **argv)
{
    Options opts;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        auto nextValue = [&](const wchar_t *flag) {
            if (i + 1 >= argc) {
                logMsg(std::wstring(L"args: ") + flag + L" needs a value");
                return std::wstring{};
            }
            return std::wstring(argv[++i]);
        };
        if (arg == L"--install-dir") opts.installDir = nextValue(L"--install-dir");
        else if (arg == L"--apply") opts.applyFrom = nextValue(L"--apply");
        else if (arg == L"--repo") opts.repo = nextValue(L"--repo");
        else if (arg == L"--uninstall") opts.uninstall = true;
        else if (arg == L"--check-update") opts.checkUpdate = true;
        else if (arg == L"--no-launch") opts.noLaunch = true;
        else if (arg == L"--no-tools") opts.noTools = true;
        else if (arg == L"--no-shortcuts") opts.noShortcuts = true;
        else if (arg == L"--no-registry") opts.noRegistry = true;
        else if (arg == L"--quiet") opts.quiet = true;
        else if (arg == L"--from-app") opts.fromApp = true;
    }
    return opts;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return kExitFailed;
    const Options opts = parseOptions(argc, argv);
    LocalFree(argv);

    logMsg(L"MoodifyUpdater starting (uninstall=" + std::wstring(opts.uninstall ? L"1" : L"0")
           + L" checkUpdate=" + (opts.checkUpdate ? L"1" : L"0")
           + L" quiet=" + (opts.quiet ? L"1" : L"0") + L")");

    if (opts.quiet) {
        const int code = dispatch(opts);
        logMsg(L"MoodifyUpdater exiting with code " + std::to_wstring(code));
        return code;
    }

    if (opts.uninstall) {
        const int answer = MessageBoxW(
            nullptr,
            L"Remove Moodify from this PC?\n\nYour library, settings, downloads and "
            L"downloaded helpers in the user folders are kept.",
            L"Moodify Updater", MB_YESNO | MB_ICONQUESTION);
        if (answer != IDYES)
            return kExitOk;
    }

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&icc);

    WNDCLASSW wc{};
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.lpszClassName = kWindowClass;
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
    if (!RegisterClassW(&wc))
        return dispatch(opts);

    HWND hwnd = CreateWindowW(kWindowClass, L"Moodify Updater",
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT,
                              CW_USEDEFAULT, 456, 158, nullptr, nullptr, instance, nullptr);
    if (!hwnd)
        return dispatch(opts);
    g_window = hwnd;
    SendMessageW(g_progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    // Center on screen.
    RECT windowRect{};
    GetWindowRect(hwnd, &windowRect);
    const int x = (GetSystemMetrics(SM_CXSCREEN) - (windowRect.right - windowRect.left)) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - (windowRect.bottom - windowRect.top)) / 2;
    SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    g_working = true;
    std::thread worker([hwnd, opts] {
        const int code = dispatch(opts);
        PostMessageW(hwnd, WM_APP_DONE, static_cast<WPARAM>(code), 0);
    });

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (worker.joinable())
        worker.join();
    g_window = nullptr;
    logMsg(L"MoodifyUpdater exiting with code " + std::to_wstring(g_exitCode));
    return g_exitCode;
}
