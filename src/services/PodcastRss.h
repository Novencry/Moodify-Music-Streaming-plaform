#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace moodify {

// One podcast episode as parsed from RSS (converted to the persistent
// PodcastEpisode record by PodcastClient).
struct PodcastRssEpisode {
    QString guid; // <guid>, falling back to the enclosure URL
    QString title;
    QString audioUrl; // enclosure URL
    int durationSec = 0;
    qint64 publishedAt = 0; // epoch seconds, 0 = unknown
};

struct PodcastFeed {
    QString title;
    QString artworkUrl;
    QVector<PodcastRssEpisode> episodes;
};

// Parses an RSS 2.0 podcast feed (with the usual iTunes extensions:
// itunes:image, itunes:duration) into a PodcastFeed. Items without an
// audio enclosure are skipped. Returns false (with `error` set) on
// malformed XML. Pure and synchronous — unit tested with fixtures.
bool parsePodcastRss(const QByteArray &xml, PodcastFeed *out, QString *error = nullptr);

} // namespace moodify
