#include <QMediaDevices>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include "DspEngine.h"
#include "Player.h"

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#endif

using namespace moodify;

class TestDspEngine : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void keepsFeedingWhileUiThreadIsBlocked();
    void drainsAndReportsFinished();
    void holdsOnlyASecondOfAudio();

private:
    DspEngine::Start startFor(quint16 generation) const;

    QTemporaryDir m_dir;
    QString m_tone;
};

void TestDspEngine::initTestCase()
{
    if (Player::ffmpegExecutable().isEmpty())
        QSKIP("ffmpeg not installed");
    if (QMediaDevices::defaultAudioOutput().isNull())
        QSKIP("no audio output device");
    QVERIFY(m_dir.isValid());
    m_tone = m_dir.filePath(QStringLiteral("tone.wav"));
    QProcess ffmpeg;
    ffmpeg.start(Player::ffmpegExecutable(),
                 {QStringLiteral("-nostdin"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                  QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                  QStringLiteral("sine=frequency=440:duration=3"), QStringLiteral("-y"), m_tone});
    QVERIFY(ffmpeg.waitForFinished(20000));
    QCOMPARE(ffmpeg.exitCode(), 0);
}

DspEngine::Start TestDspEngine::startFor(quint16 generation) const
{
    DspEngine::Start start;
    start.generation = generation;
    start.program = Player::ffmpegExecutable();
    start.args = {QStringLiteral("-nostdin"), QStringLiteral("-i"), m_tone,
                  QStringLiteral("-f"), QStringLiteral("f32le"), QStringLiteral("-ac"),
                  QStringLiteral("2"), QStringLiteral("-ar"),
                  QString::number(DspEngine::kSampleRate)};
    start.device = QMediaDevices::defaultAudioOutput();
    return start;
}

void TestDspEngine::keepsFeedingWhileUiThreadIsBlocked()
{
    DspEngine *engine = DspEngine::create();
    DspMix mix;
    mix.gain = 0.0f;
    engine->setMix(mix);
    engine->start(startFor(7));
    QTRY_VERIFY_WITH_TIMEOUT(engine->framesPlayed(7) > DspEngine::kSampleRate / 2, 10000);

    // A resize drag stalls the UI thread like this; before the audio thread
    // existed the pump ran here and the sink starved. The stall/threshold
    // pair leaves scheduling slack for loaded machines (CI runners, full
    // suite runs) while the old design still fails decisively (~0 ms fed).
    const qint64 before = engine->framesPlayed(7);
    QThread::msleep(1500);
    const qint64 fedMs = (engine->framesPlayed(7) - before) * 1000 / DspEngine::kSampleRate;
    QVERIFY2(fedMs >= 900, qPrintable(QStringLiteral("fed %1 ms during a 1500 ms UI stall").arg(fedMs)));
    QCOMPARE(engine->framesPlayed(8), qint64(-1));

    engine->shutdown();
}

void TestDspEngine::drainsAndReportsFinished()
{
    DspEngine *engine = DspEngine::create();
    DspMix mix;
    mix.gain = 0.0f;
    engine->setMix(mix);
    QSignalSpy finished(engine, &DspEngine::finished);
    engine->start(startFor(3));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 15000);
    QCOMPARE(finished.at(0).at(0).value<quint16>(), quint16(3));
    QCOMPARE(finished.at(0).at(1).toString(), QString());
    QVERIFY(engine->framesPlayed(3) >= DspEngine::kSampleRate * 29 / 10);
    engine->shutdown();
}

// Decoding runs far ahead of playback; the decoded song must not pile up here.
void TestDspEngine::holdsOnlyASecondOfAudio()
{
#ifndef Q_OS_WIN
    QSKIP("reads the process size from Windows");
#else
    const auto megabytes = [] {
        PROCESS_MEMORY_COUNTERS_EX counters{};
        GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters), sizeof counters);
        return int(counters.PrivateUsage / (1024 * 1024));
    };
    DspEngine *engine = DspEngine::create();
    DspMix mix;
    mix.gain = 0.0f;
    engine->setMix(mix);
    DspEngine::Start start = startFor(4);
    start.args = {QStringLiteral("-nostdin"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                  QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=600"),
                  QStringLiteral("-f"), QStringLiteral("f32le"), QStringLiteral("-ac"),
                  QStringLiteral("2"), QStringLiteral("-ar"),
                  QString::number(DspEngine::kSampleRate)};
    engine->start(start);
    QTRY_VERIFY_WITH_TIMEOUT(engine->framesPlayed(4) > 0, 10000);
    const int before = megabytes();
    QTest::qWait(3000); // enough to decode the ten minutes, 220 MB
    const int grown = megabytes() - before;
    QVERIFY2(grown < 20, qPrintable(QStringLiteral("grew %1 MB").arg(grown)));
    QVERIFY(engine->framesPlayed(4) > DspEngine::kSampleRate * 2);
    engine->shutdown();
#endif
}

QTEST_GUILESS_MAIN(TestDspEngine)
#include "tst_dspengine.moc"
