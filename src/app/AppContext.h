#pragma once

// Explicit bundle of app-lifetime services.
//
// Moodify still exposes most services through `X::instance()` because they
// are reached deep in the widget tree. This struct is the injection seam for
// migrating away from that: main() constructs one bundle from the existing
// singletons and passes it down, and widgets take an `AppContext &` instead
// of calling `::instance()` in their constructors. Migration is incremental;
// anything not migrated yet can keep using its singleton.
//
// See docs/ARCHITECTURE.md ("AppContext") for the inventory.

// These three predate the moodify namespace and still live at global scope.
class Navigation;
class SampleData;
class TrackRegistry;

namespace moodify {

class ArtworkCache;
class Backend;
class PlayerController;
class SavedLibrary;

struct AppContext {
    Backend &backend;
    PlayerController &playerController;
    Navigation &navigation;
    ArtworkCache &artworkCache;
    TrackRegistry &trackRegistry;
    SampleData &sampleData;
    SavedLibrary &savedLibrary;
};

} // namespace moodify
