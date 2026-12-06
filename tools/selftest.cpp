






#include "Player.h"
#include "YtDlp.h"

#include <QCoreApplication>
#include <QMediaPlayer>
#include <QTextStream>
#include <QTimer>


using namespace moodify;
int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("MusicPlayer"));
    QCoreApplication::setApplicationName(QStringLiteral("MusicPlayerSelfTest"));

    QTextStream out(stdout);

    if (argc < 2) {
        out << "usage: MusicPlayerSelfTest <youtube-video-id> [seconds]\n";
        return 2;
    }

    const QString videoId = QString::fromLocal8Bit(argv[1]);
    const int seconds = argc > 2 ? QString::fromLocal8Bit(argv[2]).toInt() : 6;

    Track track;
    track.source = TrackSource::YouTube;
    track.id = videoId;
    track.title = videoId;

    YtDlp ytdlp;
    Player player;
    int exitCode = 1;

    QObject::connect(&ytdlp, &YtDlp::audioProgress, &app, [&out](const QString &status) {
        out << "status: " << status << "\n";
        out.flush();
    });

    QObject::connect(&ytdlp, &YtDlp::audioFailed, &app,
                     [&out, &app, &exitCode](const Track &, const QString &error) {
                         out << "FAILED: " << error << "\n";
                         out.flush();
                         exitCode = 1;
                         app.exit(exitCode);
                     });

    QObject::connect(&ytdlp, &YtDlp::audioReady, &app,
                     [&out, &app, &player, &exitCode, seconds](const Track &ready,
                                                                const QString &path) {
                         out << "audio: " << path << "\n";
                         out.flush();

                         player.setCurrentTrack(ready);
                         player.playFile(path);

                         QTimer::singleShot(seconds * 1000, &app, [&out, &app, &player,
                                                                   &exitCode]() {
                             const qint64 position = player.mediaPlayer()->position();
                             const auto state = player.state();
                             out << "position: " << position << " ms, state: " << int(state)
                                 << "\n";
                             out.flush();
                             if (position > 500 || state == QMediaPlayer::PlayingState) {
                                 out << "OK\n";
                                 exitCode = 0;
                             } else {
                                 out << "FAILED: playback did not advance\n";
                                 exitCode = 1;
                             }
                             app.exit(exitCode);
                         });
                     });

    QTimer::singleShot(150000, &app, [&out, &app]() {
        out << "FAILED: timeout\n";
        out.flush();
        app.exit(1);
    });

    ytdlp.fetchAudio(track);
    return app.exec();
}
