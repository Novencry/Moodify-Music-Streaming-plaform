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

// Widget properties the popup style reads to round a top-level window.
// Menus and combo popups are rounded by default (single owner of rounded
// popup windows in the core Theme translation unit's MoodifyStyle); other
// popups opt in via Theme::roundPopup(), in-window widgets via roundClip().
inline constexpr const char *kPopupRadiusProperty = "moodifyPopupRadius";
inline constexpr const char *kPopupRoundTopProperty = "moodifyPopupRoundTop";
inline constexpr const char *kClipRadiusProperty = "moodifyClipRadius";

// Radii the stylesheet reads from these constants. Popups stay opaque
// top-level windows (a per-pixel translucent window repaints unreliably on
// Windows); a rounded window mask clips the square corners instead, while
// the QSS border-radius only rounds the painted frame.
// Android (M3 expressive) radii: overflow menus use the large shape
// (24dp) and combo popups the small shape (12dp).
inline constexpr int kMenuRadius = 24;
inline constexpr int kComboPopupRadius = 12;

// Minimal theme palette (see Theme_minimal.cpp).
inline constexpr QColor kMinimalBase{0x12, 0x12, 0x14};
inline constexpr QColor kMinimalSheetColor{0x19, 0x19, 0x1C};
inline constexpr QColor kMinimalRaised{0x24, 0x24, 0x28};
inline constexpr QColor kMinimalHover{0x30, 0x30, 0x35};
inline constexpr QColor kMinimalLine{0x2A, 0x2A, 0x2E};
inline constexpr QColor kMinimalText{0xEC, 0xEC, 0xEE};
inline constexpr QColor kMinimalMuted{0x9C, 0x9C, 0xA5};
inline constexpr QColor kMinimalAccent{0x6F, 0x95, 0x82};
QString minimalStyleSheet();

} // namespace Theme::detail
