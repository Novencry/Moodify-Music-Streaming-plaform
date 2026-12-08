#pragma once

#include <QObject>
#include <QString>

#include <functional>

class QNetworkAccessManager;

namespace moodify {

struct SpotifyTrackMeta {
    QString title;
    QString artist;
    int durationSec = 0;

    bool isValid() const { return !title.isEmpty(); }
};

class SpotifyTrackResolver : public QObject {
    Q_OBJECT
public:
    explicit SpotifyTrackResolver(QObject *parent = nullptr);

    static bool isTrackId(const QString &id);

    static SpotifyTrackMeta parsePage(const QByteArray &html);
    static QString searchQuery(const SpotifyTrackMeta &meta);

    struct Match {
        QString videoId;
        QString videoTitle;
    };
    static Match cachedMatch(const QString &spotifyId);
    static void rememberMatch(const QString &spotifyId, const Match &match);
    static void forgetMatch(const QString &spotifyId);

    void fetchMeta(const QString &spotifyId, QObject *context,
                   std::function<void(const SpotifyTrackMeta &)> done);

private:
    QNetworkAccessManager *m_network = nullptr;
};

} // namespace moodify
