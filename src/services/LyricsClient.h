#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

#include "Track.h"



class QNetworkAccessManager;
class QNetworkReply;
namespace moodify {
class ArchModuleManager;










class LyricsClient : public QObject {
    Q_OBJECT
public:
    enum class Format { Plain, Lrc, Ttml };

    explicit LyricsClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void setArchModuleManager(ArchModuleManager *modules) { m_modules = modules; }

    void fetch(const Track &track);
    void fetch(const QString &artist, const QString &title, const QString &album = {},
               int durationSec = 0, const QString &videoId = {});
    void cancel();

    // Precise candidate matching for search-based providers (pure and
    // unit-tested): normalized title/artist comparison (diacritic- and
    // punctuation-insensitive, "feat."/noise tails stripped) plus
    // duration proximity. matchScore() is higher-is-better;
    // isPlausibleMatch() is the acceptance gate — a synced wrong song
    // must never beat or pass as the right one.
    static int matchScore(const QString &queryArtist, const QString &queryTitle,
                          const QString &candArtist, const QString &candTitle,
                          int queryDurationSec, int candDurationSec, bool synced);
    static bool isPlausibleMatch(const QString &queryArtist, const QString &queryTitle,
                                 const QString &candArtist, const QString &candTitle,
                                 int queryDurationSec, int candDurationSec, bool synced);

    static QStringList allProviders();
    static bool isProviderEnabled(const QString &providerId);
    static void setProviderEnabled(const QString &providerId, bool enabled);

signals:
    void lyricsReady(const QString &artist, const QString &title, const QString &lyrics,
                     LyricsClient::Format format, const QString &provider);
    void lyricsFailed(const QString &artist, const QString &title, const QString &error);

private:
    struct Query {
        QString rawArtist;
        QString rawTitle;
        QString artist;
        QString title;
        QString album;
        QString videoId;
        int durationSec = 0;
        quint64 gen = 0;
    };

    struct FallbackPlain {
        QString artist;
        QString title;
        QString text;
        Format format = Format::Plain;
        QString provider;
        quint64 gen = 0;
    };

    void acceptLyrics(const Query &q, const QString &artist, const QString &title,
                      const QString &text, Format format, const QString &provider, int nextStep);
    void runStep(const Query &q, int stepIndex);
    void tryLrclib(const Query &q, int nextStep);
    void trySimpMusic(const Query &q, int nextStep);
    void tryBetterLyrics(const Query &q, int nextStep);
    void tryUnison(const Query &q, int nextStep);
    void tryPaxsenix(const Query &q, int nextStep);
    void tryBinimum(const Query &q, int nextStep);
    void tryLrcRed(const Query &q, int nextStep);
    void tryKuGou(const Query &q, int nextStep);
    void tryMegalobiz(const Query &q, int nextStep);

    static Format detectFormat(const QString &text);
    QNetworkReply *trackReply(QNetworkReply *reply);
    void abortCurrentReply();
    static QString cacheKeyFor(const QString &artist, const QString &title)
    {
        return (artist.trimmed() + QLatin1Char('|') + title.trimmed()).toLower();
    }

    struct CacheEntry {
        QString text;
        Format format = Format::Plain;
        QString provider;
    };

    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_currentReply = nullptr;
    ArchModuleManager *m_modules = nullptr;
    quint64 m_generation = 0;
    FallbackPlain m_fallbackPlain;
    QHash<QString, CacheEntry> m_cache;
};

Q_DECLARE_METATYPE(LyricsClient::Format)

} // namespace moodify

