#include "RecentPlaces.h"

#include <QSettings>
#include <QVariantMap>

#include <utility>

namespace moodify {
namespace {
const QString kPlacesKey = QStringLiteral("moodify/home/recentPlaces");
constexpr int kMaxPlaces = 24;
} // namespace

RecentPlaces::RecentPlaces()
{
    for (const QVariant &value : QSettings().value(kPlacesKey).toList()) {
        const QVariantMap map = value.toMap();
        m_places.append({map.value(QStringLiteral("kind")).toString(), map.value(QStringLiteral("id")).toString(),
                         map.value(QStringLiteral("title")).toString(),
                         map.value(QStringLiteral("coverKey")).toString(),
                         map.value(QStringLiteral("artworkUrl")).toString()});
    }
}

void RecentPlaces::record(const RecentPlace &place)
{
    m_places.removeIf([&place](const RecentPlace &other) {
        return other.kind == place.kind && other.id.compare(place.id, Qt::CaseInsensitive) == 0;
    });
    m_places.prepend(place);
    if (m_places.size() > kMaxPlaces)
        m_places.resize(kMaxPlaces);

    QVariantList values;
    for (const RecentPlace &saved : std::as_const(m_places)) {
        values.append(QVariantMap{{QStringLiteral("kind"), saved.kind},
                                  {QStringLiteral("id"), saved.id},
                                  {QStringLiteral("title"), saved.title},
                                  {QStringLiteral("coverKey"), saved.coverKey},
                                  {QStringLiteral("artworkUrl"), saved.artworkUrl}});
    }
    QSettings().setValue(kPlacesKey, values);
}

} // namespace moodify
