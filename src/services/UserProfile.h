#pragma once

#include <QObject>
#include <QPixmap>
#include <QString>

namespace moodify {

// Persistent local profile ("profile.json" in the app-data directory):
// the user's chosen display name / bio / avatar photo, plus the Spotify
// account name once one is connected. This replaces the old hardcoded
// demo identity — a fresh install has no name until the user sets one
// (or connects Spotify), and everything here survives restarts without
// any account.
//
// Display-name precedence: an explicitly set local name wins, then the
// connected Spotify profile name, then "You".
class UserProfile : public QObject
{
    Q_OBJECT
public:
    static UserProfile *instance();

    // Non-singleton construction against an explicit JSON file (tests).
    explicit UserProfile(QObject *parent = nullptr);
    explicit UserProfile(const QString &profilePath, QObject *parent = nullptr);

    QString displayName() const;
    // The explicitly chosen local name (empty = fall back to the
    // Spotify name / "You"). For prefilling the edit dialog.
    QString localName() const { return m_displayName; }
    void setDisplayName(const QString &name);

    // Name reported by a connected Spotify account; persisted so the
    // profile keeps showing it while the token is valid.
    void setSpotifyName(const QString &name);
    QString spotifyName() const { return m_spotifyName; }
    void clearSpotifyName() { setSpotifyName(QString()); }

    QString bio() const { return m_bio; }
    void setBio(const QString &bio);

    QString avatarPath() const { return m_avatarPath; }
    // Saves the pixmap as a PNG beside profile.json and remembers it.
    void setAvatar(const QPixmap &pixmap);
    void clearAvatar();
    QPixmap avatar() const;

    // Seconds since epoch when this profile file was first created
    // (0 if never saved).
    qint64 createdAt() const { return m_createdAt; }

    QString profilePath() const;

signals:
    void profileChanged();

private:
    void load();
    void save() const;

    QString m_profilePath; // empty = default app-data location
    QString m_displayName;
    QString m_spotifyName;
    QString m_bio;
    QString m_avatarPath;
    qint64 m_createdAt = 0;
};

} // namespace moodify
