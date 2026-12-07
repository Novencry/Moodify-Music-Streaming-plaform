#include "ProfilePage.h"

#include "AvatarWidget.h"
#include "CardActions.h"
#include "CardFactory.h"
#include "MediaCardWidget.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "Theme.h"
#include "TrackRowWidget.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>


using namespace moodify;
ProfilePage::ProfilePage(QWidget *parent)
    : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 24);
    layout->setSpacing(22);

    auto *header = new QWidget(content);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(32, 28, 32, 8);
    headerLayout->setSpacing(24);

    auto *avatar = new AvatarWidget(header);
    avatar->setFixedSize(150, 150);
    avatar->setIdentity(QStringLiteral("Alex Morgan"), QColor("#7B4DFF"), QColor("#FF5DA2"));
    m_avatar = avatar;

    auto *identity = new QVBoxLayout;
    identity->setSpacing(4);
    identity->addStretch(1);
    auto *tag = new QLabel(QStringLiteral("Profile"), header);
    tag->setFont(Theme::font(11, QFont::Bold));
    tag->setStyleSheet(QStringLiteral("color:%1; letter-spacing:1px;")
                           .arg(Theme::panelMuted(tag).name()));
    auto *name = new QLabel(QStringLiteral("Alex Morgan"), header);
    name->setFont(Theme::font(46, QFont::Black));
    auto *stats = new QLabel(
        QStringLiteral("12 Public Playlists  •  48 Followers  •  63 Following"), header);
    stats->setObjectName(QStringLiteral("MutedLabel"));
    stats->setFont(Theme::font(13));
    m_tagLabel = tag;
    m_nameLabel = name;
    m_statsLabel = stats;
    identity->addWidget(tag);
    identity->addWidget(name);
    identity->addWidget(stats);
    identity->addStretch(1);

    headerLayout->addWidget(avatar);
    headerLayout->addLayout(identity, 1);
    layout->addWidget(header);

    auto addCarousel = [this, content, layout](const QString &title,
                                               const QVector<CardData> &cards) {
        auto *section = new QWidget(content);
        auto *sectionLayout = new QVBoxLayout(section);
        sectionLayout->setContentsMargins(32, 0, 32, 0);
        sectionLayout->setSpacing(10);
        auto *label = new QLabel(title, section);
        label->setObjectName(QStringLiteral("SectionTitle"));
        sectionLayout->addWidget(label);

        auto *scrollRow = new QScrollArea(section);
        scrollRow->setWidgetResizable(true);
        scrollRow->setFrameShape(QFrame::NoFrame);
        scrollRow->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scrollRow->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scrollRow->setFixedHeight(246);
        auto *container = new QWidget(scrollRow);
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
        scrollRow->setWidget(container);
        sectionLayout->addWidget(scrollRow);
        layout->addWidget(section);
    };

    const SampleData &data = SampleData::instance();

    auto *tracksSection = new QWidget(content);
    auto *tracksLayout = new QVBoxLayout(tracksSection);
    tracksLayout->setContentsMargins(32, 0, 32, 0);
    tracksLayout->setSpacing(8);
    auto *tracksTitle = new QLabel(QStringLiteral("Top tracks this month"), tracksSection);
    tracksTitle->setObjectName(QStringLiteral("SectionTitle"));
    tracksLayout->addWidget(tracksTitle);

    auto *tracksCard = new QFrame(tracksSection);
    tracksCard->setObjectName(QStringLiteral("Card"));
    auto *tracksCardLayout = new QVBoxLayout(tracksCard);
    tracksCardLayout->setContentsMargins(12, 8, 12, 8);
    tracksCardLayout->setSpacing(0);

    QVector<Track> topTracks;
    const QVector<int> indexes = {0, 6, 9, 12, 18};
    for (int index : indexes) {
        if (index < data.tracks().size())
            topTracks.append(data.tracks().at(index));
    }
    for (int i = 0; i < topTracks.size(); ++i) {
        auto *row = new TrackRowWidget(tracksCard);
        row->setTrack(topTracks.at(i), i + 1, true, true);
        connect(row, &TrackRowWidget::playRequested, this, [topTracks](const Track &track) {
            PlayerController::instance()->playTrack(track, topTracks);
        });
        tracksCardLayout->addWidget(row);
    }
    tracksLayout->addWidget(tracksCard);
    layout->addWidget(tracksSection);

    QVector<CardData> publicPlaylists;
    for (int id : {0, 4, 5}) {
        if (const PlaylistInfo *playlist = data.playlistById(id))
            publicPlaylists.append(playlistCard(*playlist));
    }
    addCarousel(QStringLiteral("Public Playlists"), publicPlaylists);

    layout->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll);
}

void ProfilePage::setAccountName(const QString &name)
{
    if (name.isEmpty())
        return;
    if (m_nameLabel)
        m_nameLabel->setText(name);
    if (m_tagLabel)
        m_tagLabel->setText(QStringLiteral("Spotify Profile"));
    if (m_statsLabel)
        m_statsLabel->setText(QStringLiteral("Connected Spotify account"));
    if (m_avatar)
        m_avatar->setIdentity(name, QColor("#1DB954"), QColor("#14532D"));
}