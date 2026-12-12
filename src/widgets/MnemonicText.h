#pragma once

#include <QString>

// Menu items, buttons and checkboxes treat "&" as a shortcut marker, so
// a name the user or a server chose ("Rock & Roll") must double it.
inline QString mnemonicSafe(QString text)
{
    return text.replace(QLatin1Char('&'), QStringLiteral("&&"));
}
