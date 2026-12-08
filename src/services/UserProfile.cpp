#include "UserProfile.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace moodify {

UserProfile *UserProfile::instance()
{
    static UserProfile *profile = new UserProfile(QCoreApplication::instance());
    return profile;
}

UserProfile::UserProfile(QObject *parent) : UserProfile(QString(), parent)
{
}

UserProfile::UserProfile(const QString &profilePath, QObject *parent)
    : QObject(parent), m_profilePath(profilePath)
{
    load();
}

QString UserProfile::profilePath() const
{
    if (!m_profilePath.isEmpty())
        return m_profilePath;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
           + QStringLiteral("/profile.json");
}

void UserProfile::load()
{
    QFile file(profilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    m_displayName = root.value(QStringLiteral("displayName")).toString().trimmed();
    m_spotifyName = root.value(QStringLiteral("spotifyName")).toString().trimmed();
    m_bio = root.value(QStringLiteral("bio")).toString().trimmed();
    m_avatarPath = root.value(QStringLiteral("avatarPath")).toString().trimmed();
    m_createdAt = root.value(QStringLiteral("createdAt")).toVariant().toLongLong();
}

void UserProfile::save() const
{
    QJsonObject root;
    root.insert(QStringLiteral("displayName"), m_displayName);
    root.insert(QStringLiteral("spotifyName"), m_spotifyName);
    root.insert(QStringLiteral("bio"), m_bio);
    root.insert(QStringLiteral("avatarPath"), m_avatarPath);
    root.insert(QStringLiteral("createdAt"), m_createdAt);

    const QString path = profilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(root).toJson());
    file.commit();
}

QString UserProfile::displayName() const
{
    if (!m_displayName.isEmpty())
        return m_displayName;
    if (!m_spotifyName.isEmpty())
        return m_spotifyName;
    return QStringLiteral("You");
}

void UserProfile::setDisplayName(const QString &name)
{
    const QString clean = name.trimmed();
    if (clean == m_displayName)
        return;
    m_displayName = clean;
    if (m_createdAt == 0)
        m_createdAt = QDateTime::currentSecsSinceEpoch();
    save();
    emit profileChanged();
}

void UserProfile::setSpotifyName(const QString &name)
{
    const QString clean = name.trimmed();
    if (clean == m_spotifyName)
        return;
    m_spotifyName = clean;
    save();
    emit profileChanged();
}

void UserProfile::setBio(const QString &bio)
{
    const QString clean = bio.trimmed();
    if (clean == m_bio)
        return;
    m_bio = clean;
    if (m_createdAt == 0)
        m_createdAt = QDateTime::currentSecsSinceEpoch();
    save();
    emit profileChanged();
}

void UserProfile::setAvatar(const QPixmap &pixmap)
{
    if (pixmap.isNull())
        return;
    const QString path = QFileInfo(profilePath()).absolutePath()
                         + QStringLiteral("/profile-avatar.png");
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!pixmap.save(path, "PNG"))
        return;
    if (path == m_avatarPath) {
        emit profileChanged();
        return;
    }
    m_avatarPath = path;
    if (m_createdAt == 0)
        m_createdAt = QDateTime::currentSecsSinceEpoch();
    save();
    emit profileChanged();
}

void UserProfile::clearAvatar()
{
    if (m_avatarPath.isEmpty())
        return;
    QFile::remove(m_avatarPath);
    m_avatarPath.clear();
    save();
    emit profileChanged();
}

QPixmap UserProfile::avatar() const
{
    if (m_avatarPath.isEmpty())
        return QPixmap();
    return QPixmap(m_avatarPath);
}

} // namespace moodify
