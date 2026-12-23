#include "LibraryOrder.h"

#include <QSettings>
#include <QVariantMap>

#include <limits>
#include <utility>

namespace moodify {
namespace {
const QString kPinsKey = QStringLiteral("moodify/library/pins");
const QString kOrderKey = QStringLiteral("moodify/library/order");
} // namespace

LibraryOrder::LibraryOrder()
{
    const QSettings settings;
    const QVariantMap pins = settings.value(kPinsKey).toMap();
    for (auto it = pins.constBegin(); it != pins.constEnd(); ++it)
        m_pins.insert(it.key(), it.value().toBool());
    setOrder(settings.value(kOrderKey).toStringList());
}

void LibraryOrder::setPinned(const QString &key, bool pinned)
{
    m_pins.insert(key, pinned);
    QVariantMap pins;
    for (auto it = m_pins.constBegin(); it != m_pins.constEnd(); ++it)
        pins.insert(it.key(), it.value());
    QSettings().setValue(kPinsKey, pins);
}

int LibraryOrder::rank(const QString &key) const
{
    return m_ranks.value(key, std::numeric_limits<int>::max());
}

void LibraryOrder::move(const QStringList &shown, const QString &key, const QString &previousKey)
{
    QStringList order = shown;
    QString before;
    for (const QString &placed : std::as_const(m_order)) {
        if (!order.contains(placed))
            order.insert(order.indexOf(before) + 1, placed);
        before = placed;
    }
    order.removeAll(key);
    order.insert(order.indexOf(previousKey) + 1, key);
    setOrder(order);
    QSettings().setValue(kOrderKey, m_order);
}

void LibraryOrder::setOrder(const QStringList &order)
{
    m_order = order;
    m_ranks.clear();
    for (int i = 0; i < m_order.size(); ++i)
        m_ranks.insert(m_order.at(i), i);
}

} // namespace moodify
