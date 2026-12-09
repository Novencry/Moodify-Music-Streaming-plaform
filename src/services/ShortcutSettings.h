#pragma once

#include <QKeySequence>
#include <QString>
#include <QVector>

namespace moodify {

struct ShortcutAction {
    QString id;
    QString title;
    QKeySequence defaultSequence;
};

// The customizable keyboard actions (Settings -> Keyboard shortcuts).
// User overrides persist in QSettings under moodify/shortcuts/<id>;
// an empty stored sequence means "unbound".
QVector<ShortcutAction> shortcutActions();
QKeySequence shortcutSequenceFor(const QString &id);
void setShortcutSequence(const QString &id, const QKeySequence &sequence);

} // namespace moodify
