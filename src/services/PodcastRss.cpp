#include "PodcastRss.h"

#include <QDateTime>
#include <QXmlStreamReader>

namespace moodify {
namespace {

constexpr QLatin1String kItunesNs("http://www.itunes.com/dtds/podcast-1.0.dtd");

int parseDuration(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return 0;
    bool ok = false;
    const int seconds = trimmed.toInt(&ok);
    if (ok)
        return seconds;
    // itunes:duration is often "MM:SS" or "HH:MM:SS".
    const QStringList parts = trimmed.split(QLatin1Char(':'));
    int total = 0;
    for (const QString &part : parts) {
        bool partOk = false;
        const int value = part.toInt(&partOk);
        if (!partOk)
            return 0;
        total = total * 60 + value;
    }
    return total;
}

qint64 parsePubDate(const QString &text)
{
    const QString trimmed = text.trimmed();
    // RFC 822 dates in the wild use both numeric zones and the literal
    // "GMT"; Qt's RFC2822 parser rejects the named-zone form, so fall
    // back to explicit patterns before giving up.
    const QStringList formats = {
        QStringLiteral("ddd, dd MMM yyyy HH:mm:ss t"),
        QStringLiteral("ddd, d MMM yyyy HH:mm:ss t"),
        QStringLiteral("ddd, dd MMM yyyy HH:mm:ss"),
        QStringLiteral("ddd, dd MMM yyyy HH:mm:ss 'GMT'"),
        QStringLiteral("ddd, d MMM yyyy HH:mm:ss 'GMT'"),
    };
    if (const QDateTime parsed = QDateTime::fromString(trimmed, Qt::RFC2822Date);
        parsed.isValid())
        return parsed.toSecsSinceEpoch();
    for (const QString &format : formats) {
        if (const QDateTime parsed = QDateTime::fromString(trimmed, format);
            parsed.isValid())
            return parsed.toSecsSinceEpoch();
    }
    return 0;
}

QString elementText(QXmlStreamReader &reader)
{
    return reader.readElementText().trimmed();
}

} // namespace

bool parsePodcastRss(const QByteArray &xml, PodcastFeed *out, QString *error)
{
    if (!out) {
        if (error)
            *error = QStringLiteral("internal error: null output");
        return false;
    }
    *out = PodcastFeed{};

    QXmlStreamReader reader(xml);
    bool inChannel = false;
    bool inItem = false;
    bool inImage = false;
    PodcastRssEpisode episode;
    QString pendingAudioUrl;
    QString pendingAudioType;

    const auto flushEpisode = [&out, &episode, &pendingAudioUrl, &pendingAudioType] {
        episode.audioUrl = pendingAudioUrl;
        if (episode.guid.isEmpty())
            episode.guid = pendingAudioUrl;
        if (episode.title.isEmpty())
            episode.title = episode.guid;
        if (!episode.audioUrl.isEmpty())
            out->episodes.append(episode);
        episode = PodcastRssEpisode{};
        pendingAudioUrl.clear();
        pendingAudioType.clear();
    };

    while (!reader.atEnd()) {
        const QXmlStreamReader::TokenType token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QStringView name = reader.name();
            const QStringView ns = reader.namespaceUri();
            const bool isItunes = ns == kItunesNs || name.startsWith(QStringLiteral("itunes:"));

            if (name == QLatin1String("channel")) {
                inChannel = true;
            } else if (name == QLatin1String("item") && inChannel) {
                inItem = true;
            } else if (name == QLatin1String("image") && inChannel && !inItem) {
                inImage = true;
            }

            if (isItunes && name.endsWith(QLatin1String("image"))) {
                const QString href = reader.attributes().value(QStringLiteral("href")).toString();
                if (!href.isEmpty() && out->artworkUrl.isEmpty())
                    out->artworkUrl = href;
                continue;
            }

            if (inItem) {
                if (isItunes && name == QLatin1String("duration")) {
                    episode.durationSec = parseDuration(elementText(reader));
                } else if (name == QLatin1String("title")) {
                    episode.title = elementText(reader);
                } else if (name == QLatin1String("guid")) {
                    episode.guid = elementText(reader);
                } else if (name == QLatin1String("pubDate")) {
                    episode.publishedAt = parsePubDate(elementText(reader));
                } else if (name == QLatin1String("enclosure")) {
                    const QString url =
                        reader.attributes().value(QStringLiteral("url")).toString();
                    const QString type =
                        reader.attributes().value(QStringLiteral("type")).toString();
                    // Prefer the first audio enclosure; keep the first
                    // enclosure of any type as a fallback.
                    if (!url.isEmpty()
                        && (pendingAudioUrl.isEmpty() || type.startsWith(QStringLiteral("audio/")))) {
                        pendingAudioUrl = url;
                        pendingAudioType = type;
                    }
                }
                continue;
            }

            if (inChannel && !inImage && name == QLatin1String("title") && out->title.isEmpty())
                out->title = elementText(reader);
            else if (inImage && name == QLatin1String("url") && out->artworkUrl.isEmpty())
                out->artworkUrl = elementText(reader);
        } else if (token == QXmlStreamReader::EndElement) {
            if (reader.name() == QLatin1String("item") && inItem) {
                flushEpisode();
                inItem = false;
            } else if (reader.name() == QLatin1String("channel")) {
                inChannel = false;
            } else if (reader.name() == QLatin1String("image")) {
                inImage = false;
            }
        }
    }

    if (reader.hasError()) {
        if (error)
            *error = reader.errorString();
        return false;
    }
    (void)pendingAudioType;
    return true;
}

} // namespace moodify
