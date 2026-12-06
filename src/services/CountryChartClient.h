#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QVector>



class QNetworkAccessManager;
class QNetworkReply;
namespace moodify {







class CountryChartClient : public QObject
{
    Q_OBJECT
public:
    explicit CountryChartClient(QNetworkAccessManager *network, QObject *parent = nullptr);


    void fetchTopSongs();

    bool isLoading() const { return m_loading; }
    bool hasLoaded() const { return m_loaded; }

signals:

    void topSongsLoaded(const QVector<Track> &tracks, const QString &heading,
                        bool countrySpecific);
    void chartFailed(const QString &error);

private:
    void detectCountry();
    void onCountryReply(QNetworkReply *reply);
    void fetchAppleChart(const QString &countryCode);
    void onAppleReply(QNetworkReply *reply);
    void fetchDeezerChart();
    void onDeezerReply(QNetworkReply *reply);
    void finishLoading(const QVector<Track> &tracks, const QString &heading,
                       bool countrySpecific);
    void fail(const QString &error);
    QString fallbackCountryCode() const;

    QNetworkAccessManager *m_network = nullptr;
    bool m_loading = false;
    bool m_loaded = false;
    QVector<Track> m_cachedTracks;
    QString m_cachedHeading;
    bool m_cachedCountrySpecific = false;
    QString m_countryCode;
    quint64 m_generation = 0;
};

} // namespace moodify

