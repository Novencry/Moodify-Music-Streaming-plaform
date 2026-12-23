#pragma once

#include "Track.h"

#include <QFrame>
#include <QHash>
#include <QPushButton>
#include <QString>

class QLabel;
class QVBoxLayout;
namespace moodify {
struct AppContext;
class DeezerArtistClient;
}

// What is known about an artist; parts arrive one by one.
struct ArtistAbout {
    QString pictureUrl;
    QString bio;
    qint64 fans = 0;
};

// Follow / Following for one artist, in step with Your Library.
class FollowButton final : public QPushButton
{
    Q_OBJECT
public:
    explicit FollowButton(moodify::AppContext &context, QWidget *parent = nullptr);
    void setArtist(const QString &name);

private:
    void refresh();

    moodify::AppContext &m_context;
    QString m_artist;
};

// The Now playing panel's "About the artist": photo, fans, Follow and the
// first lines of the biography. A click opens the artist's page.
class ArtistAboutCard final : public QFrame
{
    Q_OBJECT
public:
    explicit ArtistAboutCard(moodify::AppContext &context, QWidget *parent = nullptr);

    // `knownBio` shows until (or unless) a biography is found online. The
    // lookup waits until the card is on screen.
    void setArtist(const QString &name, const QString &knownBio);
    void showAbout(const ArtistAbout &about);

protected:
    void showEvent(QShowEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    class Photo;
    class Clamp;

    void lookUp();

    moodify::AppContext &m_context;
    moodify::DeezerArtistClient *m_client = nullptr;
    QHash<QString, ArtistAbout> m_known;
    QString m_artist;
    Photo *m_photo = nullptr;
    QLabel *m_name = nullptr;
    QLabel *m_fans = nullptr;
    FollowButton *m_follow = nullptr;
    Clamp *m_bio = nullptr;
};

// The Now playing panel's "Credits": every artist the song names.
class CreditsCard final : public QFrame
{
    Q_OBJECT
public:
    explicit CreditsCard(moodify::AppContext &context, QWidget *parent = nullptr);
    void setTrack(const Track &track);

private:
    moodify::AppContext &m_context;
    QVBoxLayout *m_rows = nullptr;
};
