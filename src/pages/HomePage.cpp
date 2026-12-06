#include "HomePage.h"

#include "CardActions.h"
#include "CardFactory.h"
#include "QuickPickCard.h"
#include "SampleData.h"
#include "Theme.h"
#include "TrackRegistry.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

HomePage::HomePage(QWidget *parent)
    : QWidget(parent)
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
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(24, 8, 24, 24);
    contentLayout->setSpacing(26);

    contentLayout->addWidget(makeQuickPicks());
    contentLayout->addWidget(makeLiveRecentRow());
    contentLayout->addWidget(makeCountryTopRow());

    const SampleData &data = SampleData::instance();
    QVector<CardData> madeForYou;
    for (int i = 0; i < 4 && i < data.playlists().size(); ++i)
        madeForYou.append(playlistCard(data.playlists().at(i)));
    contentLayout->addWidget(makeCardRow(QStringLiteral("Made For You"), madeForYou,
                                         QStringLiteral("music")));

    contentLayout->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll, 1);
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

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    const SampleData &data = SampleData::instance();
    QVector<CardData> cards;
    for (int i = 0; i < 4 && i < data.playlists().size(); ++i)
        cards.append(playlistCard(data.playlists().at(i)));

    for (int i = 0; i < cards.size(); ++i) {
        auto *card = new QuickPickCard(section);
        card->setData(cards.at(i));
        connect(card, &QuickPickCard::activated, this, [data = cards.at(i)] { openCard(data); });
        connect(card, &QuickPickCard::playRequested, this, [data = cards.at(i)] { playCard(data); });
        grid->addWidget(card, i / 4, i % 4);
    }
    for (int column = 0; column < 4; ++column)
        grid->setColumnStretch(column, 1);
    layout->addLayout(grid);

    m_sections.append({section, QStringLiteral("music")});
    return section;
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
    if (!m_liveRecentRow || !m_liveRecentSection)
        return;

    while (QLayoutItem *item = m_liveRecentRow->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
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
    m_liveRecentSection->setVisible(shown > 0);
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

void HomePage::setCountryTopTracks(const QVector<Track> &tracks, const QString &heading)
{
    if (!m_countryRow || !m_countrySection)
        return;

    while (QLayoutItem *item = m_countryRow->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
        delete item;
    }

    if (!heading.trimmed().isEmpty() && m_countryTitle)
        m_countryTitle->setText(heading);


    TrackRegistry::instance()->remember(tracks);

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

        auto *cardWidget = new MediaCardWidget(m_countrySection);
        cardWidget->setData(card);
        connect(cardWidget, &MediaCardWidget::activated, this, [card] { openCard(card); });
        connect(cardWidget, &MediaCardWidget::playRequested, this, [card] { playCard(card); });
        m_countryRow->addWidget(cardWidget);
        ++shown;
    }
    m_countryRow->addStretch(1);
    m_countrySection->setVisible(shown > 0);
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

    m_sections.append({section, category});
    return section;
}

void HomePage::applyFilter(const QString &filter)
{
    for (const Section &section : m_sections) {
        bool visible = true;
        if (filter == QLatin1String("Music"))
            visible = section.category != QLatin1String("podcast");
        else if (filter == QLatin1String("Podcasts"))
            visible = section.category == QLatin1String("podcast");
        section.widget->setVisible(visible);
    }
}
