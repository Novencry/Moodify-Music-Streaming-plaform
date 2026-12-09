#pragma once

#include "CountryChartsManager.h"
#include "MediaCardWidget.h"

#include <QVector>
#include <QWidget>

class QGridLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;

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
    QLabel *m_countryTitle = nullptr;
    QPushButton *m_allButton = nullptr;
    QPushButton *m_musicButton = nullptr;
    QPushButton *m_podcastsButton = nullptr;
};
