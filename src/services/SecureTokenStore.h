#pragma once

#include <QString>

namespace moodify {

// At-rest protection for OAuth secrets kept in QSettings (Spotify and
// YouTube refresh/access tokens, the YouTube client secret, the Lyrica
// API key). Plaintext credentials in QSettings are readable by any
// process running as the user; on Windows they are instead stored as
// DPAPI blobs (CryptProtectData, bound to the current user account and
// machine, no UI prompt), base64-encoded behind a versioned prefix:
//
//   "dpapi1:<base64>"   DPAPI-protected (Windows)
//   "plain1:<base64>"   fallback when DPAPI is unavailable — same wire
//                       shape, but NOT encrypted; only used off Windows
//                       or if CryptProtectData unexpectedly fails, so a
//                       token is never lost to a crypto error.
//
// Values written by older versions (no prefix, raw plaintext) are read
// transparently and migrated to the protected form on first read.
// A protected value that fails to decrypt (e.g. copied to another
// machine/user) reads back as empty rather than as ciphertext, so the
// caller falls into its normal "please reconnect" path.
//
// Non-secret settings (client IDs, URLs, toggles) stay plain QSettings;
// use these helpers only for credentials.
namespace SecureTokenStore {

bool isAvailable();

// Encode a plaintext secret into its stored representation.
QString protect(const QString &plainText);

// Decode a stored representation. Legacy plaintext (no prefix) is
// returned unchanged. `*ok` is false only when a prefixed value cannot
// be decoded/decrypted.
QString unprotect(const QString &stored, bool *ok = nullptr);

// QSettings-backed accessors (default-constructed QSettings, i.e. the
// app org/name set in main()).
QString readSecret(const QString &key);
void writeSecret(const QString &key, const QString &value);
void removeSecret(const QString &key);

} // namespace SecureTokenStore

} // namespace moodify
