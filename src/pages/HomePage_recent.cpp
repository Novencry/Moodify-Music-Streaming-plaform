#include "HomePage.h"

#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "CardActions.h"
#include "LocalLibrary.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "QuickPickCard.h"
#include "SpotifyClient.h"

#include <QHBoxLayout>

#include <array>

using namespace moodify;

namespace {
constexpr int kMaxTiles = 8;
constexpr int kMixArtists = 20;

const std::array<QColor, 7> kBandColors{QColor(0xFF, 0xA3, 0x9A), QColor(0xFF, 0x5A, 0x43),
                                        QColor(0x5F, 0xA2, 0xFA), QColor(0x98, 0xF0, 0xB5),
                                        QColor(0xF4, 0x74, 0xC4), QColor(0xB4, 0xA5, 0xF5),
                                        QColor(0xFB, 0xC9, 0x5C)};

QString artistPhotoKey(const QString &name)
{
    return name + kCoverKeyArtistSeparator + QStringLiteral("photo");
}
} // namespace

void HomePage::recordPlace(const RecentPlace &place)
{
    m_places.record(place);
    refreshPlaces();
}

CardData HomePage::artistTile(const QString &name)
{
    CardData card;
    card.kind = CardData::Artist;
    card.title = name;
    for (const Track &track : std::as_const(m_recentTracks)) {
        if (artistKey(leadArtist(track.artist)) == artistKey(name)) {
            Track display = track;
            ensureDisplayData(display);
            card.coverKey = display.coverKey;
            card.color1 = display.color1;
            card.color2 = display.color2;
            m_context.artworkCache.requestArtwork(display);
            break;
        }
    }
    const QString photo = m_artists->facts().value(artistKey(name)).pictureUrl;
    if (!photo.isEmpty() || card.coverKey.isEmpty()) {
        card.coverKey = artistPhotoKey(name);
        m_context.artworkCache.requestArtwork(card.coverKey, photo);
    }
    return card;
}

QVector<CardData> HomePage::placeCardsData()
{
    QHash<QString, LocalPlaylist> playlists;
    const QVector<LocalPlaylist> stored = m_context.localLibrary.playlists();
    for (const LocalPlaylist &playlist : stored)
        playlists.insert(QString::number(playlist.id), playlist);
    const bool spotify = m_context.backend.spotify()->isAuthenticated();

    QVector<CardData> cards;
    QSet<QString> seen;
    const auto isNew = [&cards, &seen](const QString &kind, const QString &id) {
        const QString key = kind + QLatin1Char(':') + artistKey(id);
        if (cards.size() >= kMaxTiles || seen.contains(key))
            return false;
        seen.insert(key);
        return true;
    };
    const auto addPlaylist = [&](const LocalPlaylist &playlist) {
        const QString id = QString::number(playlist.id);
        if (!isNew(QStringLiteral("local"), id))
            return;
        CardData card;
        card.kind = CardData::Playlist;
        card.title = playlist.name;
        card.externalKind = QStringLiteral("local");
        card.externalId = id;
        card.coverKey = !playlist.coverUrl.isEmpty() ? playlist.coverUrl
            : playlist.firstCoverKey.isEmpty()       ? playlist.name
                                                     : playlist.firstCoverKey;
        m_context.artworkCache.requestArtwork(
            card.coverKey, playlist.coverUrl.isEmpty() ? playlist.firstArtworkUrl : playlist.coverUrl);
        cards.append(card);
    };

    for (const RecentPlace &place : m_places.places()) {
        if (place.kind == QLatin1String("artist")) {
            if (isNew(place.kind, place.id))
                cards.append(artistTile(place.title));
        } else if (place.kind == QLatin1String("local")) {
            if (playlists.contains(place.id)) // not deleted since
                addPlaylist(playlists.value(place.id));
        } else if ((place.kind == QLatin1String("liked") || spotify) && isNew(place.kind, place.id)) {
            CardData card;
            card.kind = CardData::Playlist;
            card.title = place.title;
            card.externalKind = place.kind;
            card.externalId = place.id;
            card.coverKey = place.coverKey;
            m_context.artworkCache.requestArtwork(place.coverKey, place.artworkUrl);
            cards.append(card);
        }
    }

    // Until there is enough history here: artists and playlists in turn.
    QStringList artists;
    for (const Track &track : std::as_const(m_recentTracks)) {
        const QString name = leadArtist(track.artist);
        if (!name.isEmpty() && !artists.contains(name, Qt::CaseInsensitive) && artists.size() < kMaxTiles)
            artists.append(name);
    }
    for (int i = 0; i < kMaxTiles; ++i) {
        if (i < stored.size())
            addPlaylist(stored.at(i));
        if (i < artists.size() && isNew(QStringLiteral("artist"), artists.at(i)))
            cards.append(artistTile(artists.at(i)));
    }

    for (CardData &card : cards) {
        if (card.color1.isValid())
            continue;
        const uint seed = uint(qHash(card.title));
        card.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        card.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
    }
    return cards;
}

void HomePage::refreshPlaces()
{
    if (!m_placesGrid.section || !m_artists)
        return;
    clearCards(m_placesGrid);
    const QVector<CardData> cards = placeCardsData();
    QStringList artists;
    for (const CardData &card : cards) {
        if (card.kind == CardData::Artist)
            artists.append(card.title);
        auto *tile = new QuickPickCard(m_context, m_placesGrid.section);
        tile->setData(card);
        connect(tile, &QuickPickCard::activated, this, [this, card] { openCard(m_context, card); });
        connect(tile, &QuickPickCard::playRequested, this, [this, card] {
            if (cardContext(m_context, card).isEmpty())
                openCard(m_context, card);
            else
                playCard(m_context, card);
        });
        m_placesGrid.cards.append(tile);
    }
    placeCards(m_placesGrid);
    setSectionHasContent(m_placesGrid.section, !cards.isEmpty());
    m_artists->ensure(artists);
}

void HomePage::refreshTopMixes(const PersonalizationInputs &inputs)
{
    if (!m_artists)
        return;
    clearRow(m_mixesRow);
    for (const TopMix &mix : buildTopMixes(inputs, m_artists->facts()))
        addMixCard(mix.title, mix.artist, mix.tracks);
    for (const NamedMix &mix : std::as_const(m_generatedMixes))
        addMixCard(mix.name, {}, mix.tracks);
    setSectionHasContent(m_mixesSection, m_mixesRow->count() > 0);
    m_mixesRow->addStretch(1);
    m_artists->ensure(favoriteArtists(inputs, kMixArtists));
}

void HomePage::addMixCard(const QString &title, const QString &artist, const QVector<Track> &tracks)
{
    if (tracks.isEmpty())
        return;
    Track representative = tracks.first();
    ensureDisplayData(representative);
    CardData card;
    card.kind = CardData::Playlist;
    card.title = title.startsWith(QLatin1String("Daylist: ")) ? title.mid(9) : title;
    // "Drake Mix" does not list Drake.
    card.subtitle = mixArtistsLine(tracks, title.startsWith(artist + QLatin1Char(' ')) ? artist : QString());
    card.representative = representative;
    card.coverKey = representative.coverKey;
    card.color1 = representative.color1;
    card.color2 = representative.color2;
    card.band = kBandColors[size_t(m_mixesRow->count()) % kBandColors.size()];
    if (const QString photo = m_artists->facts().value(artistKey(artist)).pictureUrl;
        !artist.isEmpty() && !photo.isEmpty()) {
        card.coverKey = artistPhotoKey(artist);
        m_context.artworkCache.requestArtwork(card.coverKey, photo);
    }

    auto *widget = new MediaCardWidget(m_context, m_mixesSection);
    widget->setData(card);
    connect(widget, &MediaCardWidget::activated, this,
            [this, title, tracks] { emit m_context.navigation.openTracksRequested(title, tracks); });
    connect(widget, &MediaCardWidget::playRequested, this,
            [this, tracks] { m_context.playerController.playTrack(tracks.first(), tracks); });
    m_mixesRow->addWidget(widget);
}
