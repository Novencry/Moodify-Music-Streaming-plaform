#pragma once

#include "CountryChartsManager.h"
#include "MediaCardWidget.h"
#include "PersonalMixes.h"
#include "RadioBuilder.h"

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


    // Top 50 chart (rank order) as album cards; country is a display name
    // or 2-letter code used for the section heading.
    void setChartTracks(const QList<moodify::ChartTrack> &tracks, const QString &country);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    struct Section {
        QWidget *widget = nullptr;
        QString category;
        bool hasContent = false;
    };

    QWidget *makeQuickPicks();
    void refreshQuickPicks();
    // Four columns when they fit at the cards' minimum width, else two.
    void placeQuickPicks();
    QWidget *makeLiveRecentRow();
    QWidget *makeCountryTopRow();
    QWidget *makeReleaseRadarRow();
    void refreshReleaseRadar();
    QWidget *makePersonalizedRow(const QString &titleText, QWidget **sectionOut,
                                 QHBoxLayout **rowOut);
    QWidget *makePromptRow();
    void playPrompt();
    void focusPromptSection();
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
    QWidget *m_quickPicksSection = nullptr;
    QGridLayout *m_quickPicksGrid = nullptr;
    QVector<QWidget *> m_quickPickCards;
    int m_quickPickColumns = 4;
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
    QWidget *m_promptSection = nullptr;
    QLineEdit *m_promptEdit = nullptr;
    bool m_personalizedBuilt = false;
    bool m_discoverFetchInFlight = false;
    // Cloud AI (Groq) pending state: prompt plan + Discover rerank. Ids
    // guard against stale replies after the user submits/refreshes again.
    quint64 m_aiPromptRequestId = 0;
    QString m_pendingPrompt;
    moodify::PersonalizationInputs m_pendingPromptInputs;
    quint64 m_aiRerankRequestId = 0;
    bool m_aiRerankInFlight = false;
    QVector<Track> m_pendingRerankTracks;
    qint64 m_pendingRerankGeneratedAt = 0;
    QLabel *m_countryTitle = nullptr;
    QPushButton *m_allButton = nullptr;
    QPushButton *m_musicButton = nullptr;
    QPushButton *m_podcastsButton = nullptr;
    QPushButton *m_promptButton = nullptr;
    QPushButton *m_djButton = nullptr;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_content = nullptr;
};
