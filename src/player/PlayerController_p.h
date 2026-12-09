#pragma once

// Private helpers shared by the PlayerController translation units.
// Nothing here is part of the app-facing API.

#include "Track.h"

namespace moodify::detail {

// Remote stream URLs are playback locations, not local files: history
// and prefetch entries keep them as-is instead of clearing the field.
inline bool isStreamUrl(const QString &value)
{
    return value.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || value.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
}

// True when two tracks are the same recording. Resolver results come
// back with decorated titles ("Song (Official Video)"), so a queued
// title that prefixes the result's " (" tail still matches.
inline bool sameSong(const Track &a, const Track &b)
{
    if (a.artist != b.artist)
        return false;
    return a.title == b.title || b.title.startsWith(a.title + QStringLiteral(" ("));
}

} // namespace moodify::detail
