#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

namespace moodify {

// How the user arranged the library sidebar: which entries are pinned and
// the hand-made order. Entries are named by the sidebar's stable keys, so
// the arrangement survives restarts and accounts that connect later.
class LibraryOrder
{
public:
    // Reads the saved arrangement from QSettings; changes save themselves.
    LibraryOrder();

    // `byDefault` applies until the user pins or unpins the entry.
    bool isPinned(const QString &key, bool byDefault) const { return m_pins.value(key, byDefault); }
    void setPinned(const QString &key, bool pinned);

    // Position in the hand-made order; entries never placed come last.
    int rank(const QString &key) const;
    // Puts `key` right after `previousKey` (empty: first). `shown` is the
    // order of the entries that exist now; placed entries that are missing
    // from it (a disconnected account) keep their place.
    void move(const QStringList &shown, const QString &key, const QString &previousKey);

private:
    void setOrder(const QStringList &order);

    QHash<QString, bool> m_pins;
    QStringList m_order;
    QHash<QString, int> m_ranks;
};

} // namespace moodify
