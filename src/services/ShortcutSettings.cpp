#include "ShortcutSettings.h"

#include <QSettings>

namespace moodify {

QVector<ShortcutAction> shortcutActions()
{
    return {
        {QStringLiteral("playPause"), QStringLiteral("Play / pause"),
         QKeySequence(Qt::Key_Space)},
        {QStringLiteral("nextTrack"), QStringLiteral("Next track"),
         QKeySequence(QKeySequence::Forward)},
        {QStringLiteral("previousTrack"), QStringLiteral("Previous track"),
         QKeySequence(QKeySequence::Back)},
        {QStringLiteral("volumeUp"), QStringLiteral("Volume up"),
         QKeySequence(Qt::CTRL | Qt::Key_Up)},
        {QStringLiteral("volumeDown"), QStringLiteral("Volume down"),
         QKeySequence(Qt::CTRL | Qt::Key_Down)},
        {QStringLiteral("toggleMute"), QStringLiteral("Mute"),
         QKeySequence(Qt::CTRL | Qt::Key_M)},
        {QStringLiteral("toggleShuffle"), QStringLiteral("Shuffle"),
         QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S)},
        {QStringLiteral("searchFocus"), QStringLiteral("Focus search"),
         QKeySequence(Qt::CTRL | Qt::Key_K)},
        {QStringLiteral("lyricsToggle"), QStringLiteral("Lyrics"),
         QKeySequence(Qt::CTRL | Qt::Key_L)},
        {QStringLiteral("queueToggle"), QStringLiteral("Queue panel"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Q)},
        {QStringLiteral("miniPlayer"), QStringLiteral("Mini-player"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M)},
        {QStringLiteral("fullscreen"), QStringLiteral("Fullscreen"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F)},
    };
}

QKeySequence shortcutSequenceFor(const QString &id)
{
    const QString key = QStringLiteral("moodify/shortcuts/%1").arg(id);
    const QSettings settings;
    if (settings.contains(key))
        return QKeySequence(settings.value(key).toString());
    for (const ShortcutAction &action : shortcutActions()) {
        if (action.id == id)
            return action.defaultSequence;
    }
    return {};
}

void setShortcutSequence(const QString &id, const QKeySequence &sequence)
{
    QSettings().setValue(QStringLiteral("moodify/shortcuts/%1").arg(id), sequence.toString());
}

} // namespace moodify
