#pragma once

#include "Track.h"

#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

namespace moodify {

// ListenBrainz scrobbling (free, MusicBrainz-ecosystem; Last.fm's API
// is paid now). Submits one "single" listen per qualified play,
// PlayerController decides qualification (>= 30 s listened or played
// to completion, the same rule ListeningStats uses for its charts).
// Disabled by default; needs a user token from
// listenbrainz.org/profile (stored via SecureTokenStore by Settings).
class ScrobbleClient : public QObject
{
    Q_OBJECT
public:
    explicit ScrobbleClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    bool isEnabled() const { return m_enabled; }
    void setEnabled(bool enabled);

    void setToken(const QString &token);
    bool hasToken() const { return !m_token.isEmpty(); }

    // Fire-and-forget submit; no-ops unless enabled and a token exists.
    void submitListen(const Track &track, qint64 listenedAtSecs);
    // GET /1/validate-token -> tokenValid(valid, userName).
    void validateToken();
    // ListenBrainz answers 200 for a wrong token too, with "valid": false.
    static bool tokenAccepted(const QByteArray &reply, QString *userName);

signals:
    void tokenValid(bool valid, const QString &userName);
    void tokenCheckFailed();
    void submitFailed(const QString &error);

private:
    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_reply = nullptr;
    bool m_enabled = false;
    QString m_token;
};

} // namespace moodify
