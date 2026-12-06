#pragma once

#include "MediaCardWidget.h"

#include <QVector>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QPushButton;



class HomePage : public QWidget
{
    Q_OBJECT
public:
    explicit HomePage(QWidget *parent = nullptr);


    void setRecentTracks(const QVector<Track> &tracks);


    void setCountryTopTracks(const QVector<Track> &tracks, const QString &heading);

private:
    struct Section {
        QWidget *widget = nullptr;
        QString category;
    };

    QWidget *makeQuickPicks();
    QWidget *makeLiveRecentRow();
    QWidget *makeCountryTopRow();
    QWidget *makeCardRow(const QString &title, const QVector<CardData> &cards,
                         const QString &category);
    void applyFilter(const QString &filter);

    QVector<Section> m_sections;
    QWidget *m_liveRecentSection = nullptr;
    QHBoxLayout *m_liveRecentRow = nullptr;
    QWidget *m_countrySection = nullptr;
    QHBoxLayout *m_countryRow = nullptr;
    QLabel *m_countryTitle = nullptr;
    QPushButton *m_allButton = nullptr;
    QPushButton *m_musicButton = nullptr;
    QPushButton *m_podcastsButton = nullptr;
};
