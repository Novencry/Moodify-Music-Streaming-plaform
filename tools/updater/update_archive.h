#pragma once

// Shared format between MoodifyPayloadPacker (build time) and
// MoodifyUpdater (run time): a plain copy of the updater EXE with a
// compressed payload appended, then a text manifest, then a fixed
// footer. No external libraries: SHA-256 via BCrypt, per-file LZMS
// compression via the Windows Compression API (Cabinet.dll).
//
// Layout: [template EXE][file blobs][manifest][footer 48 bytes]
//
// Manifest (UTF-8, tab-separated, one entry per line):
//   MOODIFY-UPDATER-MANIFEST\t1
//   V\t<app version, e.g. 3.7.0>
//   F\t<relative path>\t<abs offset>\t<stored size>\t<raw size>\t<sha256 hex>\t<flags>
//   T\t<helper name>\t<direct download URL>\t<sha256 hex>
//   Z\t<helper name>\t<zip URL>\t<zip sha256 hex>\t<exe sha256 hex>
//   END
// F flags: 0 = install into the app folder, 1 = run from staging then
// discard (the VC++ redistributable). T/Z entries describe the pinned
// third-party helpers (yt-dlp / FFmpeg) the updater downloads ONLY when
// the user has no usable copy anywhere; they are never shipped loose.

#ifndef WIN32_LEAN_ANDMEAN
#define WIN32_LEAN_ANDMEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <compressapi.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace upd {

inline constexpr char kArchiveMagic[8] = {'M', 'O', 'O', 'D', 'U', 'P', 'D', '1'};
inline constexpr uint32_t kFooterSize = 48;
inline constexpr uint32_t kFormatVersion = 1;

struct Footer {
    char magic[8]; // kArchiveMagic
    uint64_t manifestOffset;
    uint64_t manifestSize;
    uint64_t payloadBytes; // total stored blob bytes (info only)
    uint32_t footerSize;   // kFooterSize
    uint32_t formatVersion;
    char tailMagic[8]; // kArchiveMagic again
};
static_assert(sizeof(Footer) == 48, "footer layout is an on-disk format");

// --- SHA-256 (BCrypt) -------------------------------------------------------

inline bool sha256(const uint8_t *data, size_t size, uint8_t out[32])
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0
        || BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) != 0)
        goto done;
    if (size > 0 && BCryptHashData(hash, const_cast<PUCHAR>(data),
                                   static_cast<ULONG>(size), 0) != 0)
        goto done;
    if (BCryptFinishHash(hash, out, 32, 0) != 0)
        goto done;
    ok = true;
done:
    if (hash)
        BCryptDestroyHash(hash);
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

inline std::string toHex(const uint8_t *data, size_t size)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 0xF]);
    }
    return out;
}

inline std::string sha256Hex(const uint8_t *data, size_t size)
{
    uint8_t digest[32];
    if (!sha256(data, size, digest))
        return {};
    return toHex(digest, sizeof(digest));
}

// Streaming file hash (downloaded helpers can be ~100 MB).
inline bool sha256FileHex(const std::wstring &path, std::string &outHex)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    std::vector<uint8_t> buffer(1024 * 1024);
    uint8_t digest[32];
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0
        && BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        ok = true;
        DWORD read = 0;
        while (ok && ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) {
            if (read == 0)
                break;
            if (BCryptHashData(hash, buffer.data(), read, 0) != 0)
                ok = false;
        }
        if (ok && BCryptFinishHash(hash, digest, 32, 0) == 0)
            outHex = toHex(digest, sizeof(digest));
        else
            ok = false;
    }
    if (hash)
        BCryptDestroyHash(hash);
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(file);
    return ok;
}

inline bool equalHex(const std::string &a, const std::string &b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'F')
            x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'F')
            y = static_cast<char>(y - 'A' + 'a');
        if (x != y)
            return false;
    }
    return true;
}

// --- LZMS compression (Windows Compression API) ------------------------------

inline bool compressLzms(const uint8_t *data, size_t size, std::vector<uint8_t> &out)
{
    out.clear();
    if (size == 0)
        return true;
    COMPRESSOR_HANDLE compressor = nullptr;
    if (CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &compressor) == FALSE)
        return false;
    bool ok = false;
    size_t cap = size + size / 8 + 1024 * 1024;
    for (int attempt = 0; attempt < 4 && !ok; ++attempt) {
        out.assign(cap, 0);
        SIZE_T used = 0;
        if (Compress(compressor, data, size, out.data(), cap, &used) == TRUE) {
            out.resize(used);
            ok = true;
        } else {
            cap *= 2;
        }
    }
    CloseCompressor(compressor);
    return ok;
}

inline bool decompressLzms(const uint8_t *data, size_t size, size_t rawSize,
                           std::vector<uint8_t> &out)
{
    out.assign(rawSize, 0);
    if (rawSize == 0)
        return true;
    DECOMPRESSOR_HANDLE decompressor = nullptr;
    if (CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &decompressor) == FALSE)
        return false;
    SIZE_T used = 0;
    const BOOL ok = Decompress(decompressor, data, size, out.data(), rawSize, &used);
    CloseDecompressor(decompressor);
    return ok == TRUE && used == rawSize;
}

} // namespace upd
