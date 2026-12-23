#include "Track.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace {

void computeVariant(const Track &track, TrackVariant &variant, QString &badge)
{
    const QString title = track.title.toLower();
    auto finish = [&variant, &badge](TrackVariant v, const QString &b) {
        variant = v;
        badge = b;
    };

    if (title.contains(QStringLiteral("official music video"))
        || title.contains(QStringLiteral("music video"))
        || title.contains(QStringLiteral("official video"))
        || title.contains(QStringLiteral("(mv)")) || title.contains(QStringLiteral("[mv]"))
        || title.contains(QStringLiteral("music vid"))) {
        finish(TrackVariant::MusicVideo, QStringLiteral("Music Video"));
        return;
    }
    if (title.contains(QStringLiteral("lyric video")) || title.contains(QStringLiteral("lyrics video"))
        || title.contains(QStringLiteral("official lyric"))) {
        finish(TrackVariant::LyricVideo, QStringLiteral("Lyric Video"));
        return;
    }

    static thread_local const QRegularExpression liveWord(QStringLiteral(R"(\blive\b)"));
    const auto liveMatch = liveWord.match(title);
    if (liveMatch.hasMatch() && liveMatch.capturedStart() > 0) {
        finish(TrackVariant::Live, QStringLiteral("Live"));
        return;
    }

    static thread_local const QRegularExpression remixWord(QStringLiteral(R"(\bremix\b)"));
    if (remixWord.match(title).hasMatch()) {
        finish(TrackVariant::Remix, QStringLiteral("Remix"));
        return;
    }

    static thread_local const QRegularExpression coverWord(QStringLiteral(R"(\bcover\b)"));
    if (coverWord.match(title).hasMatch()) {
        finish(TrackVariant::Cover, QStringLiteral("Cover"));
        return;
    }

    static thread_local const QRegularExpression acousticWord(QStringLiteral(R"(\bacoustic\b)"));
    if (acousticWord.match(title).hasMatch()) {
        finish(TrackVariant::Acoustic, QStringLiteral("Acoustic"));
        return;
    }

    static thread_local const QRegularExpression otherWord(
        QStringLiteral(R"(\b(karaoke|instrumental|nightcore|sped\s*up|slowed(?:\s*\+\s*reverb)?|reverb|lo-?fi|8d)\b)"));
    const auto otherMatch = otherWord.match(title);
    if (otherMatch.hasMatch()) {
        static thread_local const QRegularExpression keyword(
            QStringLiteral(R"(\b(karaoke|instrumental|nightcore|sped\s*up|slowed(?:\s*\+\s*reverb)?|reverb|lo-?fi|8d)\b)"),
            QRegularExpression::CaseInsensitiveOption);
        const auto match = keyword.match(track.title);
        finish(TrackVariant::Other,
               match.hasMatch() ? match.captured(1).trimmed() : QString());
        return;
    }

    finish(TrackVariant::Original, QString());
}

} // namespace

TrackVariant trackVariantOf(const Track &track)
{
    if (track.variantComputed)
        return track.variant;
    TrackVariant variant;
    QString badge;
    computeVariant(track, variant, badge);
    return variant;
}

QString trackVariantBadge(const Track &track)
{
    if (track.variantComputed)
        return track.variantBadge;
    TrackVariant variant;
    QString badge;
    computeVariant(track, variant, badge);
    return badge;
}

QString trackVariantLabel(const Track &track)
{
    return trackVariantBadge(track);
}

QString originalTrackTitle(const Track &track)
{
    QString title = track.title;

    static thread_local const QRegularExpression bracketed(QStringLiteral(R"([\[(][^\]\)]*[\]\)])"));
    static thread_local const QRegularExpression noiseWord(
        QStringLiteral(R"(\b(official|music\s*video|lyric|video|audio|visualizer|live|cover|remix|acoustic|karaoke|instrumental|hd|hq|4k|explicit|remaster|performance|nightcore|sped|slowed|reverb|lo-?fi|8d|mv|topic)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    QString cleaned;
    int last = 0;
    QRegularExpressionMatchIterator it = bracketed.globalMatch(title);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (!noiseWord.match(match.captured()).hasMatch())
            continue;
        cleaned += title.mid(last, match.capturedStart() - last);
        last = match.capturedEnd();
    }
    cleaned += title.mid(last);
    title = cleaned;

    static thread_local const QRegularExpression officialTail(QStringLiteral(R"(\s*-\s*official\b.*$)"),
                                                  QRegularExpression::CaseInsensitiveOption);
    title.remove(officialTail);
    static thread_local const QRegularExpression coverByTail(QStringLiteral(R"(\s+cover\s+by\s+.*$)"),
                                                  QRegularExpression::CaseInsensitiveOption);
    title.remove(coverByTail);
    const int pipe = title.indexOf(QStringLiteral(" | "));
    if (pipe > 0)
        title = title.left(pipe);
    return title.simplified();
}

bool isOfficialLabelTrack(const Track &track)
{
    static const QStringList labels = {
        QStringLiteral("polyeast records"), QStringLiteral("sony music"),
        QStringLiteral("universal music"), QStringLiteral("star music"),
        QStringLiteral("mca music"), QStringLiteral("ivory music"),
        QStringLiteral("warner music"), QStringLiteral("himig ng kabataan"),
    };
    const QString artist = track.artist.simplified().toLower();
    if (artist.endsWith(QStringLiteral("- topic")) || artist.endsWith(QStringLiteral(" topic")))
        return true;
    if (artist.contains(QStringLiteral("vevo")))
        return true;
    for (const QString &label : labels) {
        if (artist.contains(label))
            return true;
    }
    return false;
}

QVector<ArtistCredit> creditedArtists(const Track &track)
{
    // Names that contain what otherwise separates two artists.
    static const QStringList whole{QStringLiteral("Tyler, The Creator"), QStringLiteral("Earth, Wind & Fire"),
                                   QStringLiteral("Crosby, Stills, Nash & Young"),
                                   QStringLiteral("Crosby, Stills & Nash"), QStringLiteral("Blood, Sweat & Tears"),
                                   QStringLiteral("Emerson, Lake & Palmer"), QStringLiteral("Peter, Paul and Mary")};
    static const QRegularExpression feat(QStringLiteral(R"(\s*[(\[]?\s*\b(?:feat|ft|featuring)\b\.?\s+)"),
                                         QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression titleFeat(
        QStringLiteral(R"([(\[\s](?:feat|ft|featuring)\b\.?\s+([^)\]]+))"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression comma(QStringLiteral(R"(\s*[,;]\s*)"));
    static const QRegularExpression guests(QStringLiteral(R"(\s*(?:[,;&]|\band\b)\s*)"),
                                           QRegularExpression::CaseInsensitiveOption);

    QVector<ArtistCredit> credits;
    const auto add = [&credits](QString text, const QRegularExpression &separator, bool featured) {
        QStringList names;
        for (const QString &name : whole) {
            const qsizetype at = text.indexOf(name, 0, Qt::CaseInsensitive);
            if (at < 0)
                continue;
            names.append(text.mid(at, name.size()));
            text.replace(at, name.size(), QStringLiteral(","));
        }
        names += text.split(separator, Qt::SkipEmptyParts);
        for (QString name : std::as_const(names)) {
            name = name.trimmed();
            const bool known = std::any_of(credits.cbegin(), credits.cend(), [&name](const ArtistCredit &credit) {
                return credit.name.compare(name, Qt::CaseInsensitive) == 0;
            });
            if (!name.isEmpty() && !known)
                credits.append({name, featured});
        }
    };

    const QRegularExpressionMatch split = feat.match(track.artist);
    add(split.hasMatch() ? track.artist.left(split.capturedStart()) : track.artist, comma, false);
    if (split.hasMatch())
        add(track.artist.mid(split.capturedEnd()).remove(QLatin1Char(')')).remove(QLatin1Char(']')), guests, true);
    if (const QRegularExpressionMatch match = titleFeat.match(track.title); match.hasMatch())
        add(match.captured(1), guests, true);
    return credits;
}

QString defaultCoverKey(const Track &track)
{
    const QString base = track.album.isEmpty() ? track.title : track.album;
    const QString artist = track.artist.simplified().toLower();
    if (artist.isEmpty())
        return base;
    return base + kCoverKeyArtistSeparator + artist;
}

void ensureDisplayData(Track &track)
{
    const QString albumOnlyKey = track.album.isEmpty() ? track.title : track.album;
    if (track.coverKey.isEmpty() || track.coverKey == albumOnlyKey)
        track.coverKey = defaultCoverKey(track);
    if (!track.color1.isValid() || !track.color2.isValid()) {
        const uint seed = uint(qHash(track.coverKey));
        track.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        track.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
    }
    if (!track.variantComputed) {
        computeVariant(track, track.variant, track.variantBadge);
        track.variantComputed = true;
    }
}
