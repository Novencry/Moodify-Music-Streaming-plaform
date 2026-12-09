#pragma once

// Private seam between the Theme translation units. Public callers keep
// using Theme.h; nothing here is part of the app-facing API.

#include <QColor>

namespace Theme::detail {

// Snapshot of the mutable palette state the stylesheet builder needs.
// applyTrackTheme()/setAccent()/setDarkMode() own the real state; taking
// a copy keeps a stylesheet build internally consistent.
struct StyleState {
    QColor accent;
    bool darkMode = false;
    QColor surface;
    QColor content;
    QColor card;
    QColor hover;
};

StyleState styleState();

} // namespace Theme::detail
