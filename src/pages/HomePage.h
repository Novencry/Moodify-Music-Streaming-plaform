#pragma once

#include "ArtistCatalog.h"
#include "CountryChartsManager.h"
#include "MediaCardWidget.h"
#include "PersonalMixes.h"
#include "RadioBuilder.h"
#include "RecentPlaces.h"

#include <QVector>
#include <QWidget>

class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;

namespace moodify {
struct AppContext;
}

class HomePage : public QWidget
{
    Q_OBJECT
public:
    explicit HomePage(moodify::AppContext &context, QWidget *parent = nullptr);


    void setRecentTracks(const QVector<Track> &tracks);

    // Puts a playlist or artist the user went to first in the top tiles.
    void recordPlace(const moodify::RecentPlace &place);


    // Top 50 chart (rank order) as album cards; country is a display name
    // or 2-letter code used for the section heading.
    void setChartTracks(const QList<moodify::ChartTrack> &tracks, const QString &country);

    // Reflects DJ-session state on the top-bar DJ button (checked while
    // a session is playing; clicking it starts/skips sets).
    void setDjActive(bool active);

signals:
    void djButtonClicked();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    struct Section {
        QWidget *widget = nullptr;
        QString category;
        bool hasContent = false;
    };

    // Cards in four columns when they fit at their minimum width, else two.
    struct CardGrid {
        QWidget *section = nullptr;
        QGridLayout *layout = nullptr;
        QVector<QWidget *> cards;
    };
    QWidget *makeCardGrid(const QString &title, CardGrid &grid);
    void clearCards(CardGrid &grid);
    static void clearRow(QHBoxLayout *row);
    static void discardCard(QWidget *card);
    void placeCards(const CardGrid &grid);
    void refreshQuickPicks();
    // The top tiles: recent playlists and artists, without a heading.
    void refreshPlaces();
    QVector<CardData> placeCardsData();
    CardData artistTile(const QString &name);
    void refreshTopMixes(const moodify::PersonalizationInputs &inputs);
    void addMixCard(const QString &title, const QString &artist, const QVector<Track> &tracks);
    QWidget *makeLiveRecentRow();
    QWidget *makeCountryTopRow();
    QWidget *makeReleaseRadarRow();
    void refreshReleaseRadar();
    QWidget *makePersonalizedRow(const QString &titleText, QWidget **sectionOut,
                                 QHBoxLayout **rowOut);
    void refreshPersonalizedSections();
    // Hidden + banned-artist preferences for filtering home rows.
    moodify::RadioPreferences tastePreferences() const;
    QWidget *makeCardRow(const QString &title, const QVector<CardData> &cards,
                         const QString &category);
    void applyFilter(const QString &filter);
    void setSectionHasContent(QWidget *widget, bool hasContent);
    void updateSectionVisibility();

    moodify::AppContext &m_context;
    QVector<Section> m_sections;
    QString m_filter = QStringLiteral("All");
    QLabel *m_emptyLabel = nullptr;
    CardGrid m_placesGrid;
    CardGrid m_quickPicksGrid;
    int m_gridColumns = 4;
    moodify::RecentPlaces m_places;
    moodify::ArtistCatalog *m_artists = nullptr;
    // Discover Weekly, Daily Mix and the daylist, shown after the top mixes.
    struct NamedMix {
        QString name;
        QVector<Track> tracks;
    };
    QVector<NamedMix> m_generatedMixes;
    QVector<Track> m_recentTracks;
    QList<moodify::ChartTrack> m_chartTracks;
    QVector<Track> m_chartPlayList;
    QWidget *m_liveRecentSection = nullptr;
    QHBoxLayout *m_liveRecentRow = nullptr;
    QWidget *m_countrySection = nullptr;
    QHBoxLayout *m_countryRow = nullptr;
    QWidget *m_radarSection = nullptr;
    QHBoxLayout *m_radarRow = nullptr;
    QWidget *m_mixesSection = nullptr;
    QHBoxLayout *m_mixesRow = nullptr;
    QWidget *m_smartSection = nullptr;
    QHBoxLayout *m_smartRow = nullptr;
    bool m_personalizedBuilt = false;
    bool m_discoverFetchInFlight = false;
    // Cloud AI (Groq) pending state: Discover rerank. The id guards
    // against stale replies after a refresh.
    quint64 m_aiRerankRequestId = 0;
    bool m_aiRerankInFlight = false;
    QVector<Track> m_pendingRerankTracks;
    qint64 m_pendingRerankGeneratedAt = 0;
    QLabel *m_countryTitle = nullptr;
    QPushButton *m_allButton = nullptr;
    QPushButton *m_musicButton = nullptr;
    QPushButton *m_podcastsButton = nullptr;
    QPushButton *m_djButton = nullptr;
};
