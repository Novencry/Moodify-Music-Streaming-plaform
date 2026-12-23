#pragma once

#include <QJsonObject>
#include <QObject>
#include <QLatin1String>
#include <QString>

class QNetworkAccessManager;

namespace moodify {

class LocalLibrary;

// Crash reporting: after a session that did not exit cleanly, collects
// an operational snapshot (versions, device/OS facts, aggregate counts,
// install id, the scrubbed tail of the app log, the crash stack) and
// sends it to the configured diagnostics endpoint. The log tail can
// contain song titles and searches. Nothing is sent after a clean
// session, and the "Send crash reports" setting (default on) turns
// sending off entirely. With no endpoint configured (build-time
// MOODIFY_DIAGNOSTICS_URL, the MOODIFY_DIAGNOSTICS_ENDPOINT env var, or
// the moodify/diagnostics/endpoint setting), reports queue locally in
// <app-data>/diagnostics-outbox and flush when an endpoint appears.
class DiagnosticsReporter : public QObject
{
    Q_OBJECT
public:
    explicit DiagnosticsReporter(QNetworkAccessManager *network, LocalLibrary *library,
                                 QObject *parent = nullptr);

    static constexpr QLatin1String kSendCrashReportsKey{"moodify/diagnostics/sendCrashReports"};
    static bool crashReportsEnabled();
    static bool hasEndpoint();

    QJsonObject collectSnapshot() const;
    QString outboxDirectory() const;

private:
    void scheduleSend(int delayMs);
    void flushOutbox();
    void queueReport(const QJsonObject &snapshot);
    void postReport(const QString &endpoint, const QByteArray &payload,
                    const QString &outboxFile);

    QNetworkAccessManager *m_network = nullptr;
    LocalLibrary *m_library = nullptr;
    bool m_crashedLastSession = false;
};

} // namespace moodify
