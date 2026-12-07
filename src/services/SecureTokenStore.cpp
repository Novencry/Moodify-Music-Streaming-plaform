#include "SecureTokenStore.h"

#include <QSettings>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

#include <optional>

namespace moodify {
namespace SecureTokenStore {
namespace {

const QString kDpapiPrefix = QStringLiteral("dpapi1:");
const QString kPlainPrefix = QStringLiteral("plain1:");

#ifdef Q_OS_WIN
std::optional<QByteArray> dpapiProtect(const QByteArray &plain)
{
    DATA_BLOB input{DWORD(plain.size()),
                    reinterpret_cast<BYTE *>(const_cast<char *>(plain.constData()))};
    DATA_BLOB output{};
    if (!CryptProtectData(&input, L"Moodify", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &output))
        return std::nullopt;
    QByteArray result(reinterpret_cast<const char *>(output.pbData), int(output.cbData));
    LocalFree(output.pbData);
    return result;
}

std::optional<QByteArray> dpapiUnprotect(const QByteArray &cipher)
{
    DATA_BLOB input{DWORD(cipher.size()),
                    reinterpret_cast<BYTE *>(const_cast<char *>(cipher.constData()))};
    DATA_BLOB output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &output))
        return std::nullopt;
    QByteArray result(reinterpret_cast<const char *>(output.pbData), int(output.cbData));
    LocalFree(output.pbData);
    return result;
}
#endif

} // namespace

bool isAvailable()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

QString protect(const QString &plainText)
{
    if (plainText.isEmpty())
        return {};
#ifdef Q_OS_WIN
    if (const auto cipher = dpapiProtect(plainText.toUtf8()))
        return kDpapiPrefix + QString::fromLatin1(cipher->toBase64());
    qWarning() << "SecureTokenStore: CryptProtectData failed, storing fallback encoding";
#endif
    return kPlainPrefix + QString::fromLatin1(plainText.toUtf8().toBase64());
}

QString unprotect(const QString &stored, bool *ok)
{
    if (ok)
        *ok = true;
    if (stored.startsWith(kDpapiPrefix)) {
#ifdef Q_OS_WIN
        const QByteArray cipher =
            QByteArray::fromBase64(stored.mid(kDpapiPrefix.size()).toLatin1());
        if (const auto plain = dpapiUnprotect(cipher))
            return QString::fromUtf8(*plain);
        if (ok)
            *ok = false;
        qWarning() << "SecureTokenStore: CryptUnprotectData failed (value protected "
                      "for another user/machine?)";
        return {};
#else
        // DPAPI blob on a non-Windows build: cannot decrypt here.
        if (ok)
            *ok = false;
        return {};
#endif
    }
    if (stored.startsWith(kPlainPrefix)) {
        return QString::fromUtf8(
            QByteArray::fromBase64(stored.mid(kPlainPrefix.size()).toLatin1()));
    }
    // Legacy plaintext written before this store existed.
    return stored;
}

QString readSecret(const QString &key)
{
    const QString stored = QSettings().value(key).toString();
    if (stored.isEmpty())
        return {};
    const bool isCurrentFormat =
        stored.startsWith(kDpapiPrefix) || stored.startsWith(kPlainPrefix);
    const QString value = unprotect(stored);
    if (!isCurrentFormat && !value.isEmpty()) {
        // One-time migration of a plaintext secret written by an older
        // build: rewrite it protected so plaintext does not linger.
        writeSecret(key, value);
        qInfo() << "SecureTokenStore: migrated plaintext secret at" << key
                << "to protected storage";
    }
    return value;
}

void writeSecret(const QString &key, const QString &value)
{
    if (value.isEmpty()) {
        QSettings().remove(key);
        return;
    }
    QSettings().setValue(key, protect(value));
}

void removeSecret(const QString &key)
{
    QSettings().remove(key);
}

} // namespace SecureTokenStore
} // namespace moodify
