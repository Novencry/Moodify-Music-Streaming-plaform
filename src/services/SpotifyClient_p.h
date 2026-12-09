#pragma once

// Shared Spotify endpoint constants and response helpers. Internal to the
// Spotify client TUs.

#include "Track.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>

namespace moodify::detail {


inline const QString kRedirectUri = QStringLiteral("http://127.0.0.1:8888/callback");
inline const QString kAuthorizeUrl = QStringLiteral("https://accounts.spotify.com/authorize");
inline const QString kTokenUrl = QStringLiteral("https://accounts.spotify.com/api/token");
inline const QString kApiBase = QStringLiteral("https://api.spotify.com/v1");

// Spotify Client IDs are 32 hexadecimal characters. Anything else
// (a Google OAuth secret "GOCSPX-...", a YouTube client ID, …) can
// never authorize — Spotify just shows "client_id: Invalid" in the
// browser, with no way back since Connect only prompts when the
// stored ID is empty. Validate up front instead.
inline bool looksLikeSpotifyClientId(const QString &value)
{
    const QString id = value.trimmed();
    if (id.size() != 32)
        return false;
    for (const QChar ch : id) {
        if (!ch.isDigit()
            && !(ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
            && !(ch >= QLatin1Char('A') && ch <= QLatin1Char('F')))
            return false;
    }
    return true;
}

inline QString randomString(int length) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    QString result;
    result.reserve(length);
    for (int i = 0; i < length; ++i) {
        const int index = QRandomGenerator::system()->bounded(int(sizeof(alphabet) - 1));
        result.append(QLatin1Char(alphabet[index]));
    }
    return result;
}



inline QString normalizeForMatch(const QString &text) {
    QString out;
    bool lastWasSpace = true;
    for (const QChar ch : text.toLower()) {
        if (ch.isLetterOrNumber()) {
            out.append(ch);
            lastWasSpace = false;
        } else if (!lastWasSpace) {
            out.append(QLatin1Char(' '));
            lastWasSpace = true;
        }
    }
    return out.trimmed();
}

inline QString base64Url(const QByteArray &data) {
    return QString::fromLatin1(
        data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

inline Track parseTrackObject(const QJsonObject &object) {
    Track track;
    track.source = TrackSource::Spotify;
    track.id = object.value("id").toString();
    track.title = object.value("name").toString();

    QStringList artists;
    const QJsonArray artistArray = object.value("artists").toArray();
    for (const QJsonValue &artist : artistArray)
        artists << artist.toObject().value("name").toString();
    track.artist = artists.join(QStringLiteral(", "));

    const QJsonObject album = object.value("album").toObject();
    track.album = album.value("name").toString();
    track.albumId = album.value("id").toString();
    track.durationSec = object.value("duration_ms").toInt() / 1000;

    const QJsonArray images = album.value("images").toArray();
    if (!images.isEmpty())
        track.artworkUrl = images.first().toObject().value("url").toString();

    return track;
}



} // namespace moodify::detail