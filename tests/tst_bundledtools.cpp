#include "Player.h"
#include "YtDlp.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace moodify;

// The updater downloads pinned yt-dlp/FFmpeg copies into
// %LOCALAPPDATA%\Moodify\tools (only when no usable copy exists) and
// both resolvers must prefer that folder: env overrides still win,
// PATH and the legacy install-folder copies remain fallbacks behind it.
// Both resolvers cache statically, so the environment is set up once in
// initTestCase before either is called.
class TestBundledTools : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_localAppData;

    bool makeTool(const QString &name)
    {
        const QString dir = m_localAppData.path() + QStringLiteral("/Moodify/tools");
        if (!QDir().mkpath(dir))
            return false;
        QFile file(dir + QLatin1Char('/') + name);
        return file.open(QIODevice::WriteOnly) && file.write("stub") == 4;
    }

    QString expectedTool(const QString &name) const
    {
        return QString::fromUtf8(qgetenv("LOCALAPPDATA"))
               + QStringLiteral("/Moodify/tools/") + name;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_localAppData.isValid());
        qunsetenv("FFMPEG_PATH");
        qunsetenv("YTDLP_PATH");
        qputenv("LOCALAPPDATA", m_localAppData.path().toUtf8());
        QVERIFY(makeTool(QStringLiteral("ffmpeg.exe")));
        QVERIFY(makeTool(QStringLiteral("yt-dlp.exe")));
    }

    void ffmpegPrefersManagedToolsDir()
    {
        QCOMPARE(Player::ffmpegExecutable(), expectedTool(QStringLiteral("ffmpeg.exe")));
    }

    void ytDlpPrefersManagedToolsDir()
    {
        QCOMPARE(YtDlp::executable(), expectedTool(QStringLiteral("yt-dlp.exe")));
    }
};

QTEST_GUILESS_MAIN(TestBundledTools)
#include "tst_bundledtools.moc"
