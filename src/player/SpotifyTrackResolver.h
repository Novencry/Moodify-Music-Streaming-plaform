#pragma once

#include "YtDlp.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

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

    // A remembered YouTube match for one Spotify track. durationSec is the
    // video's length (0 when unknown, as in entries written by older builds).
    struct Match {
        QString videoId;
        QString videoTitle;
        int durationSec = 0;
    };

    // Rejected video ids kept per track, newest last. The search asks for
    // 3 hits, so a small cap still always leaves candidates.
    static constexpr int kMaxRejectedIds = 5;

    // Cache store layout (spotify-matches.json): spotifyId ->
    //   { "v": videoId, "t": title, "d": videoSec, "x": [rejectedVideoIds] }
    // "d" and "x" are optional, so files from older builds load unchanged.
    // The functions below are pure (no disk) so they can be unit tested;
    // the file-backed functions further down are thin wrappers over them.

    // True when a cached video of `cachedSec` can stand in for a song of
    // `expectedSec`: the same length tolerance YtDlp::pickSearchMatch applies
    // to search hits. Unknown lengths (either side 0) are accepted.
    static bool durationFits(int cachedSec, int expectedSec);
    // The cached match for `spotifyId`, or an empty Match. An entry whose
    // length does not fit `expectedSec` is treated as absent and
    // *mismatched is set so the caller can purge it.
    static Match lookupMatch(const QJsonObject &store, const QString &spotifyId,
                             int expectedSec, bool *mismatched = nullptr);
    // Stores `match`, keeping the track's rejected ids.
    static QJsonObject withMatch(QJsonObject store, const QString &spotifyId, const Match &match);
    // Drops the cached match. With `reject` its video id joins the rejected
    // list so later searches skip it; without, the video stays eligible.
    static QJsonObject withoutMatch(QJsonObject store, const QString &spotifyId, bool reject);
    static QStringList rejectedIdsIn(const QJsonObject &store, const QString &spotifyId);
    // `candidates` minus every hit whose video id is in `rejected`.
    static QVector<YtSearchCandidate> withoutRejected(const QVector<YtSearchCandidate> &candidates,
                                                      const QStringList &rejected);

    static QString matchFilePath();
    // expectedSec is the Spotify track length (0 = unknown). A cached match
    // whose length does not fit it is dropped from the file and not returned.
    static Match cachedMatch(const QString &spotifyId, int expectedSec = 0);
    static void rememberMatch(const QString &spotifyId, const Match &match);
    // Plain drop (a failed download); the video stays eligible next time.
    static void forgetMatch(const QString &spotifyId);
    // The user said the match is wrong: drop it and never pick that video
    // for this track again. Returns the rejected video id (empty if none).
    static QString rejectMatch(const QString &spotifyId);
    static QStringList rejectedIds(const QString &spotifyId);

    void fetchMeta(const QString &spotifyId, QObject *context,
                   std::function<void(const SpotifyTrackMeta &)> done);

private:
    QNetworkAccessManager *m_network = nullptr;
};

} // namespace moodify
