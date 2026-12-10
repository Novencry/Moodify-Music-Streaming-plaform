#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

class QNetworkAccessManager;

namespace moodify {

class LocalLibrary;

// Always-on diagnostics: collects an anonymous operational snapshot
// (versions, device/OS facts, startup + crash flags, scrubbed log
// tail, aggregate counts — never track titles, history contents, or
// file paths beyond scrubbed log lines) and sends it to the configured
// diagnostics endpoint. There is deliberately no on/off setting;
// Settings carries a read-only disclosure row instead. With no
// endpoint configured (build-time MOODIFY_DIAGNOSTICS_URL, the
// MOODIFY_DIAGNOSTICS_ENDPOINT env var, or the
// moodify/diagnostics/endpoint setting), reports queue locally in
// <app-data>/diagnostics-outbox and flush when an endpoint appears.
class DiagnosticsReporter : public QObject
{
    Q_OBJECT
public:
    explicit DiagnosticsReporter(QNetworkAccessManager *network, LocalLibrary *library,
                                 QObject *parent = nullptr);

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
