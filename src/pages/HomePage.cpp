#include "HomePage.h"

#include "AppContext.h"
#include "CardActions.h"
#include "CardFactory.h"
#include "ArtworkCache.h"
#include "PlayerController.h"
#include "QuickPickCard.h"
#include "Theme.h"
#include "TrackRegistry.h"

#include <QButtonGroup>
#include <QResizeEvent>
#include <QStyle>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>

namespace {
constexpr int kContentSideMargins = 48;
} // namespace

HomePage::HomePage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *filterBar = new QWidget(this);
    auto *filterLayout = new QHBoxLayout(filterBar);
    filterLayout->setContentsMargins(24, 12, 24, 12);
    filterLayout->setSpacing(8);
    auto makeChip = [this](const QString &text) {
        auto *chip = new QPushButton(text, this);
        chip->setProperty("chip", true);
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFixedHeight(30);
        return chip;
    };
    m_allButton = makeChip(QStringLiteral("All"));
    m_musicButton = makeChip(QStringLiteral("Music"));
    m_podcastsButton = makeChip(QStringLiteral("Podcasts"));
    m_allButton->setChecked(true);
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(m_allButton, 0);
    group->addButton(m_musicButton, 1);
    group->addButton(m_podcastsButton, 2);
    filterLayout->addWidget(m_allButton);
    filterLayout->addWidget(m_musicButton);
    filterLayout->addWidget(m_podcastsButton);
    filterLayout->addStretch(1);
    root->addWidget(filterBar);

    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        applyFilter(id == 0 ? QStringLiteral("All")
                            : id == 1 ? QStringLiteral("Music")
                                      : QStringLiteral("Podcasts"));
    });

    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(kContentSideMargins / 2, 8, kContentSideMargins / 2, 24);
    contentLayout->setSpacing(26);

    // Home shows only real data: shuffled Quick Picks (recent + chart),
    // the user's recent listening, and the live Top 50 chart.
    contentLayout->addWidget(makeQuickPicks());
    contentLayout->addWidget(makeLiveRecentRow());
    contentLayout->addWidget(makeCountryTopRow());

    m_emptyLabel = new QLabel(content);
    m_emptyLabel->setObjectName(QStringLiteral("SmallMuted"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setContentsMargins(0, 48, 0, 0);
    contentLayout->addWidget(m_emptyLabel);

    contentLayout->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll, 1);
    updateSectionVisibility();
}

QWidget *HomePage::makeQuickPicks()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("Quick picks"), section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    m_quickPicksGrid = new QGridLayout;
    m_quickPicksGrid->setContentsMargins(0, 0, 0, 0);
    m_quickPicksGrid->setHorizontalSpacing(8);
    m_quickPicksGrid->setVerticalSpacing(8);
    layout->addLayout(m_quickPicksGrid);

    section->hide();
    m_quickPicksSection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::refreshQuickPicks()
{
    if (!m_quickPicksGrid || !m_quickPicksSection)
        return;

    while (QLayoutItem *item = m_quickPicksGrid->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            // Deferred: a clicked card may still be inside its own
            // mouseReleaseEvent stack when a rebuild runs.
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    m_quickPickCards.clear();

    // Pool = recently played + Top 50 chart tracks (de-duplicated), shown
    // in random order like Spotify's Quick picks. Refreshed whenever the
    // underlying data loads/updates.
    QVector<Track> pool;
    QSet<QString> seen;
    const auto addToPool = [&pool, &seen](Track track) {
        const QString key = track.title.toLower() + QLatin1Char('|')
            + track.artist.toLower();
        if (seen.contains(key))
            return;
        seen.insert(key);
        ensureDisplayData(track);
        pool.append(track);
    };
    for (const Track &track : m_recentTracks)
        addToPool(track);
    for (const moodify::ChartTrack &chart : m_chartTracks) {
        Track track;
        track.title = chart.title;
        track.artist = chart.artist;
        track.artworkUrl = chart.artworkUrl;
        track.coverKey = QStringLiteral("chart:#%1  %2%3")
                             .arg(chart.rank)
                             .arg(chart.title,
                                  chart.artist.isEmpty()
                                      ? QString()
                                      : QStringLiteral(" - ") + chart.artist);
        addToPool(track);
    }

    for (int i = pool.size() - 1; i > 0; --i) {
        const int j = int(QRandomGenerator::global()->bounded(quint32(i + 1)));
        pool.swapItemsAt(i, j);
    }

    const int shown = qMin(8, pool.size());
    for (int i = 0; i < shown; ++i) {
        const Track &track = pool.at(i);
        m_context.artworkCache.requestArtwork(track);

        CardData card;
        card.title = track.title;
        card.subtitle = track.artist;
        card.coverKey = track.coverKey.isEmpty()
            ? moodify::ArtworkCache::keyFor(track)
            : track.coverKey;
        card.color1 = track.color1;
        card.color2 = track.color2;
        card.representative = track;
        card.kind = CardData::Song;

        auto *cardWidget = new QuickPickCard(m_quickPicksSection);
        cardWidget->setData(card);
        connect(cardWidget, &QuickPickCard::activated, this, [card] { playCard(card); });
        connect(cardWidget, &QuickPickCard::playRequested, this, [card] { playCard(card); });
        m_quickPickCards.append(cardWidget);
    }
    placeQuickPicks();

    setSectionHasContent(m_quickPicksSection, shown > 0);
}

void HomePage::placeQuickPicks()
{
    for (QWidget *card : std::as_const(m_quickPickCards))
        m_quickPicksGrid->removeWidget(card);
    for (int i = 0; i < m_quickPickCards.size(); ++i)
        m_quickPicksGrid->addWidget(m_quickPickCards.at(i), i / m_quickPickColumns,
                                    i % m_quickPickColumns);
    for (int column = 0; column < 4; ++column)
        m_quickPicksGrid->setColumnStretch(column, column < m_quickPickColumns ? 1 : 0);
}

void HomePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int spacing = m_quickPicksGrid ? m_quickPicksGrid->horizontalSpacing() : 0;
    const int fourWide = 4 * QuickPickCard::kMinWidth + 3 * spacing + kContentSideMargins
                         + style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int columns = width() >= fourWide ? 4 : 2;
    if (columns == m_quickPickColumns)
        return;
    m_quickPickColumns = columns;
    if (m_quickPicksGrid)
        placeQuickPicks();
}

QWidget *HomePage::makeLiveRecentRow()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *title = new QLabel(QStringLiteral("Recently played"), section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    m_liveRecentRow = new QHBoxLayout(container);
    m_liveRecentRow->setContentsMargins(0, 0, 0, 0);
    m_liveRecentRow->setSpacing(12);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    section->hide();
    m_liveRecentSection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::setRecentTracks(const QVector<Track> &tracks)
{
    m_recentTracks = tracks;
    if (!m_liveRecentRow || !m_liveRecentSection)
        return;

    while (QLayoutItem *item = m_liveRecentRow->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    int shown = 0;
    for (const Track &source : tracks) {
        if (shown >= 10)
            break;
        Track track = source;
        ensureDisplayData(track);

        CardData card;
        card.title = track.title;
        card.subtitle = track.artist;
        card.coverKey = track.coverKey;
        card.color1 = track.color1;
        card.color2 = track.color2;
        card.representative = track;
        card.kind = CardData::Song;

        auto *cardWidget = new MediaCardWidget(m_liveRecentSection);
        cardWidget->setData(card);
        connect(cardWidget, &MediaCardWidget::activated, this, [card] { openCard(card); });
        connect(cardWidget, &MediaCardWidget::playRequested, this, [card] { playCard(card); });
        m_liveRecentRow->addWidget(cardWidget);
        ++shown;
    }
    m_liveRecentRow->addStretch(1);
    setSectionHasContent(m_liveRecentSection, shown > 0);
    refreshQuickPicks();
}

QWidget *HomePage::makeCountryTopRow()
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    m_countryTitle = new QLabel(QStringLiteral("Top songs in your country"), section);
    m_countryTitle->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(m_countryTitle);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    m_countryRow = new QHBoxLayout(container);
    m_countryRow->setContentsMargins(0, 0, 0, 0);
    m_countryRow->setSpacing(12);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    section->hide();
    m_countrySection = section;
    m_sections.append({section, QStringLiteral("music")});
    return section;
}

void HomePage::setChartTracks(const QList<moodify::ChartTrack> &tracks,
                              const QString &country)
{
    m_chartTracks = tracks;
    if (!m_countryRow || !m_countrySection)
        return;

    while (QLayoutItem *item = m_countryRow->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    if (m_countryTitle) {
        const QString label = country.trimmed().isEmpty()
            ? QStringLiteral("your country")
            : country.trimmed().left(1).toUpper() + country.trimmed().mid(1);
        m_countryTitle->setText(QStringLiteral("Top 50 in %1").arg(label));
    }

    // Convertible playback context: clicking a card plays that track with
    // the whole chart as its queue (Next follows chart order).
    m_chartPlayList.clear();
    m_chartPlayList.reserve(tracks.size());
    for (const moodify::ChartTrack &chart : tracks) {
        Track track;
        track.title = chart.title;
        track.artist = chart.artist;
        track.artworkUrl = chart.artworkUrl;
        track.coverKey = QStringLiteral("chart:#%1  %2%3")
                             .arg(chart.rank)
                             .arg(chart.title,
                                  chart.artist.isEmpty()
                                      ? QString()
                                      : QStringLiteral(" - ") + chart.artist);
        ensureDisplayData(track);
        m_chartPlayList.append(track);
    }
    m_context.trackRegistry.remember(m_chartPlayList);

    // Album-style cards (square cover, title, artist) in chart order.
    for (const Track &track : m_chartPlayList) {
        CardData card;
        card.title = track.title;
        card.subtitle = track.artist;
        card.coverKey = track.coverKey;
        card.color1 = track.color1;
        card.color2 = track.color2;
        card.representative = track;
        card.kind = CardData::Song;

        auto *cardWidget = new MediaCardWidget(m_countrySection);
        cardWidget->setData(card);
        connect(cardWidget, &MediaCardWidget::activated, this, [this, track] {
            m_context.playerController.playTrack(track, m_chartPlayList);
        });
        connect(cardWidget, &MediaCardWidget::playRequested, this, [this, track] {
            m_context.playerController.playTrack(track, m_chartPlayList);
        });
        m_countryRow->addWidget(cardWidget);
    }
    m_countryRow->addStretch(1);
    setSectionHasContent(m_countrySection, !m_chartPlayList.isEmpty());
    refreshQuickPicks();
}

QWidget *HomePage::makeCardRow(const QString &titleText, const QVector<CardData> &cards,
                               const QString &category)
{
    auto *section = new QWidget(this);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *title = new QLabel(titleText, section);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto *scroll = new QScrollArea(section);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(246);

    auto *container = new QWidget(scroll);
    auto *row = new QHBoxLayout(container);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(12);

    for (const CardData &data : cards) {
        auto *card = new MediaCardWidget(container);
        card->setData(data);
        connect(card, &MediaCardWidget::activated, this, [data] { openCard(data); });
        connect(card, &MediaCardWidget::playRequested, this, [data] { playCard(data); });
        row->addWidget(card);
    }
    row->addStretch(1);
    scroll->setWidget(container);
    layout->addWidget(scroll);

    m_sections.append({section, category, true});
    return section;
}

void HomePage::applyFilter(const QString &filter)
{
    m_filter = filter;
    updateSectionVisibility();
}

void HomePage::setSectionHasContent(QWidget *widget, bool hasContent)
{
    for (Section &section : m_sections) {
        if (section.widget == widget)
            section.hasContent = hasContent;
    }
    updateSectionVisibility();
}

void HomePage::updateSectionVisibility()
{
    bool anyVisible = false;
    for (const Section &section : std::as_const(m_sections)) {
        bool matchesFilter = true;
        if (m_filter == QLatin1String("Music"))
            matchesFilter = section.category != QLatin1String("podcast");
        else if (m_filter == QLatin1String("Podcasts"))
            matchesFilter = section.category == QLatin1String("podcast");
        const bool visible = matchesFilter && section.hasContent;
        section.widget->setVisible(visible);
        anyVisible = anyVisible || visible;
    }
    if (m_emptyLabel) {
        m_emptyLabel->setText(m_filter == QLatin1String("Podcasts")
                                  ? QStringLiteral("No podcasts yet")
                                  : QStringLiteral("Nothing here yet"));
        m_emptyLabel->setVisible(!anyVisible);
    }
}
