#pragma once

// Explicit bundle of app-lifetime services.
//
// Moodify still exposes most services through `X::instance()` because they
// are reached deep in the widget tree. This struct is the injection seam for
// migrating away from that: main() constructs one bundle from the existing
// singletons and passes it down, and widgets take an `AppContext &` instead
// of calling `::instance()` in their constructors. The widget tree (pages,
// panels, widgets) is migrated; service implementations below the UI (and
// the static Theme helpers) still use their singletons internally.
//
// See docs/ARCHITECTURE.md ("AppContext") for the inventory.

// These three predate the moodify namespace and still live at global scope.
class Navigation;
class SampleData;
class TrackRegistry;

namespace moodify {

class ArtworkCache;
class Backend;
class LocalLibrary;
class PlayerController;
class SavedLibrary;
class UserProfile;

struct AppContext {
    Backend &backend;
    PlayerController &playerController;
    Navigation &navigation;
    ArtworkCache &artworkCache;
    TrackRegistry &trackRegistry;
    SampleData &sampleData;
    SavedLibrary &savedLibrary;
    LocalLibrary &localLibrary;
    UserProfile &userProfile;
};

} // namespace moodify
