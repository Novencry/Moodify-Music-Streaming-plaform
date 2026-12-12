// MoodifyPayloadPacker: appends a compressed payload + manifest to a
// built MoodifyUpdater.exe template, producing the single-file
// MoodifyUpdater.exe that ships as a release asset (fresh install,
// update and uninstall all from that one file).
//
//   MoodifyPayloadPacker --template <MoodifyUpdater.exe>
//                        --stage <staging dir>
//                        --out <MoodifyUpdater.exe>
//                        --version <x.y.z>
//                        [--exclude <file name>]...
//                        [--tool <name> <url> <sha256>]...
//                        [--tool-zip <name> <zipUrl> <zipSha256> <exeSha256>]...
//
// Tool entries carry the pinned URLs/hashes from tools.lock.json; the
// packer never embeds the helper binaries themselves.

#include "update_archive.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <set>

namespace {

std::wstring selfName = L"MoodifyPayloadPacker";

bool readAll(const std::wstring &path, std::vector<uint8_t> &out)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) == TRUE && size.QuadPart >= 0
              && size.QuadPart <= 512ll * 1024 * 1024;
    out.assign(ok ? static_cast<size_t>(size.QuadPart) : 0, 0);
    DWORD done = 0;
    ok = ok && (size.QuadPart == 0
                || ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &done, nullptr) == TRUE);
    CloseHandle(file);
    return ok;
}

bool writeAll(HANDLE file, const uint8_t *data, size_t size)
{
    size_t written = 0;
    while (written < size) {
        const DWORD chunk = static_cast<DWORD>(
            (size - written) > 64u * 1024u * 1024u ? 64u * 1024u * 1024u : (size - written));
        DWORD n = 0;
        if (WriteFile(file, data + written, chunk, &n, nullptr) != TRUE || n == 0)
            return false;
        written += n;
    }
    return true;
}

std::wstring lower(std::wstring s)
{
    for (wchar_t &c : s)
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    return s;
}

std::wstring baseName(const std::wstring &path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

// Recursively collect files under dir as paths relative to dir.
bool collect(const std::wstring &dir, const std::wstring &prefix,
             std::vector<std::pair<std::wstring, std::wstring>> &out)
{
    WIN32_FIND_DATAW fd{};
    const std::wstring pattern = dir + L"\\*.*";
    HANDLE find = FindFirstFileW(pattern.c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE)
        return false;
    bool ok = true;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        const std::wstring rel = prefix.empty() ? fd.cFileName : prefix + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ok = collect(dir + L"\\" + fd.cFileName, rel, out) && ok;
        } else {
            out.emplace_back(rel, dir + L"\\" + fd.cFileName);
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    return ok;
}

std::string narrow(const std::wstring &wide)
{
    std::string out;
    out.reserve(wide.size());
    for (wchar_t c : wide)
        out.push_back(c < 128 ? static_cast<char>(c) : '?');
    return out;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    std::wstring templatePath, stageDir, outPath, version;
    std::set<std::wstring> excludes;
    std::vector<std::string> toolLines;
    bool argError = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        auto next = [&](const wchar_t *what) -> std::wstring {
            if (i + 1 >= argc) {
                std::wcerr << selfName << ": " << what << " needs a value\n";
                argError = true;
                return {};
            }
            return argv[++i];
        };
        if (arg == L"--template") templatePath = next(L"--template");
        else if (arg == L"--stage") stageDir = next(L"--stage");
        else if (arg == L"--out") outPath = next(L"--out");
        else if (arg == L"--version") version = next(L"--version");
        else if (arg == L"--exclude") excludes.insert(lower(next(L"--exclude")));
        else if (arg == L"--tool") {
            const std::wstring name = next(L"--tool name");
            const std::wstring url = next(L"--tool url");
            const std::wstring sha = next(L"--tool sha256");
            toolLines.push_back("T\t" + narrow(name) + "\t" + narrow(url) + "\t" + narrow(sha));
        } else if (arg == L"--tool-zip") {
            const std::wstring name = next(L"--tool-zip name");
            const std::wstring url = next(L"--tool-zip zipUrl");
            const std::wstring zipSha = next(L"--tool-zip zipSha256");
            const std::wstring exeSha = next(L"--tool-zip exeSha256");
            toolLines.push_back("Z\t" + narrow(name) + "\t" + narrow(url) + "\t"
                                + narrow(zipSha) + "\t" + narrow(exeSha));
        } else {
            std::wcerr << selfName << ": unknown argument " << arg << "\n";
            return 2;
        }
        if (argError)
            return 2;
    }
    if (templatePath.empty() || stageDir.empty() || outPath.empty() || version.empty()) {
        std::wcerr << L"usage: MoodifyPayloadPacker --template <exe> --stage <dir> "
                      L"--out <exe> --version <x.y.z> [--exclude <name>] "
                      L"[--tool <name> <url> <sha>] [--tool-zip <name> <zipUrl> <zipSha> <exeSha>]\n";
        return 2;
    }

    std::vector<uint8_t> templateBytes;
    if (!readAll(templatePath, templateBytes)) {
        std::wcerr << selfName << L": cannot read template " << templatePath << "\n";
        return 1;
    }
    std::vector<std::pair<std::wstring, std::wstring>> files;
    if (!collect(stageDir, L"", files)) {
        std::wcerr << selfName << L": cannot read stage dir " << stageDir << "\n";
        return 1;
    }
    std::sort(files.begin(), files.end(),
              [](const auto &a, const auto &b) { return lower(a.first) < lower(b.first); });

    HANDLE out = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) {
        std::wcerr << selfName << L": cannot create " << outPath << "\n";
        return 1;
    }
    uint64_t offset = 0;
    auto fail = [&](const wchar_t *what) {
        std::wcerr << selfName << L": " << what << "\n";
        CloseHandle(out);
        return 1;
    };
    if (!writeAll(out, templateBytes.data(), templateBytes.size()))
        return fail(L"writing template failed");
    offset += templateBytes.size();
    const uint64_t payloadStart = offset;

    std::string manifest = "MOODIFY-UPDATER-MANIFEST\t1\nV\t" + narrow(version) + "\n";
    uint64_t totalRaw = 0;
    int count = 0;
    for (const auto &[rel, full] : files) {
        if (excludes.count(lower(baseName(rel))))
            continue;
        std::vector<uint8_t> raw;
        if (!readAll(full, raw))
            return fail(L"cannot read staged file");
        const std::string sha = upd::sha256Hex(raw.data(), raw.size());
        if (sha.empty())
            return fail(L"hashing staged file failed");
        std::vector<uint8_t> stored;
        if (!upd::compressLzms(raw.data(), raw.size(), stored))
            return fail(L"compressing staged file failed");
        if (!stored.empty() && !writeAll(out, stored.data(), stored.size()))
            return fail(L"writing payload blob failed");
        // vc_redist is executed from staging, never installed.
        const int flags = lower(baseName(rel)) == L"vc_redist.x64.exe" ? 1 : 0;
        manifest += "F\t" + narrow(rel) + "\t" + std::to_string(offset) + "\t"
                    + std::to_string(stored.size()) + "\t" + std::to_string(raw.size())
                    + "\t" + sha + "\t" + std::to_string(flags) + "\n";
        offset += stored.size();
        totalRaw += raw.size();
        ++count;
    }
    for (const std::string &line : toolLines)
        manifest += line + "\n";
    manifest += "END\n";

    const uint64_t manifestOffset = offset;
    if (!writeAll(out, reinterpret_cast<const uint8_t *>(manifest.data()), manifest.size()))
        return fail(L"writing manifest failed");
    offset += manifest.size();

    upd::Footer footer{};
    std::memcpy(footer.magic, upd::kArchiveMagic, 8);
    std::memcpy(footer.tailMagic, upd::kArchiveMagic, 8);
    footer.manifestOffset = manifestOffset;
    footer.manifestSize = manifest.size();
    footer.payloadBytes = offset - upd::kFooterSize - payloadStart;
    footer.footerSize = upd::kFooterSize;
    footer.formatVersion = upd::kFormatVersion;
    if (!writeAll(out, reinterpret_cast<const uint8_t *>(&footer), sizeof(footer)))
        return fail(L"writing footer failed");
    CloseHandle(out);

    std::wcout << selfName << L": packed " << count << L" files (" << (totalRaw / (1024 * 1024))
               << L" MB raw) into " << outPath << L" ("
               << ((offset + upd::kFooterSize) / (1024 * 1024)) << L" MB)\n";
    return 0;
}
