#pragma once

#include "Track.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;

namespace moodify {

// Cloud-only AI client (Groq free tier, bring-your-own-key).
//
// There is deliberately no local/loopback endpoint: requests always go to
// the HTTPS Groq OpenAI-compatible API. The API key is supplied by the
// user in Settings (stored via SecureTokenStore/DPAPI) and the model id is
// configurable because free-tier model availability changes over time.
//
// All requests are asynchronous with a per-request id so callers can
// supersede/ignore stale replies; every operation has a local fallback in
// the caller (template DJ lines, rule-based
// personal mixes), so failures, timeouts and free-tier 429s degrade to
// today's behaviour instead of breaking playback.
class AiClient : public QObject
{
    Q_OBJECT
public:
    explicit AiClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    bool isEnabled() const { return m_enabled; }
    bool isConfigured() const;
    QString model() const { return m_model; }

    // (Re)reads enabled/model/key from QSettings + SecureTokenStore.
    // Settings calls this after persisting any of the three.
    void reloadConfig();
    void setEnabled(bool enabled) { m_enabled = enabled; }
    void setModel(const QString &model) { m_model = model.trimmed(); }
    void setApiKey(const QString &apiKey) { m_apiKey = apiKey.trimmed(); }

    // High-level operations. Each returns a request id (> 0) to match
    // against the reply signals, or 0 when not configured (callers check
    // isConfigured() first and use their local fallback).
    quint64 requestDjLines(const QVector<Track> &tracks, int hourOfDay);
    // AI-curated song dataset for a DJ set: the model returns real song
    // picks (title/artist only) seeded by the caller's taste context;
    // the caller resolves/validates them against a catalog API.
    quint64 requestDjSetDataset(const QString &seedContext);
    quint64 requestRerank(const QString &mixName, const QVector<Track> &candidates);
    // Neural speech synthesis (Groq audio speech API, Orpheus voice):
    // async; speechReady carries the WAV bytes. Returns 0 when not
    // configured or the text is empty (callers fall back to OS voices).
    quint64 requestSpeech(const QString &text);

    void cancelAll();

    static QString endpointUrl();
    static QString speechEndpointUrl();
    static QString defaultModel();
    // TTS model/voice (QSettings moodify/ai/ttsModel|ttsVoice; defaults
    // canopylabs/orpheus-v1-english + "autumn").
    static QString ttsModel();
    static QString ttsVoice();
    static QJsonObject buildSpeechRequestBody(const QString &text, const QString &model,
                                              const QString &voice);

    // Release builds may bake in a shared Groq key (CMake
    // MOODIFY_GROQ_API_KEY). It is only a fallback: a user key from
    // Settings always wins, and the Cloud AI toggle defaults on only
    // when a baked key exists and the user has never set the toggle.
    static QString bakedApiKey();
    static bool hasBakedApiKey();

    // Pure helpers (unit-tested, no network).
    static QString contentFromResponse(const QByteArray &payload, QString *error = nullptr);
    static bool jsonObjectFromContent(const QString &content, QJsonObject *out);
    static QHash<QString, QString> parseDjLines(const QString &content,
                                                const QVector<Track> &tracks);
    static QVector<Track> parseDjSetDataset(const QString &content);
    static QVector<int> parseRerankIndices(const QString &content, int candidateCount);
    static QJsonObject buildRequestBody(const QString &model, const QString &system,
                                        const QString &user, int maxTokens, double temperature);

signals:
    void djLinesReady(quint64 requestId, const QHash<QString, QString> &lines);
    void rerankReady(quint64 requestId, const QVector<int> &indices);
    void speechReady(quint64 requestId, const QByteArray &wavData);
    void djDatasetReady(quint64 requestId, const QVector<Track> &tracks);
    void aiRequestFailed(quint64 requestId, const QString &operation, const QString &error);

private:
    enum class Op { DjLines, Rerank, Speech, DjDataset };

    static QString opName(Op op);
    quint64 startRequest(Op op, const QString &system, const QString &user, int maxTokens,
                         double temperature);

    QNetworkAccessManager *m_network = nullptr;
    QHash<quint64, QNetworkReply *> m_pending;
    quint64 m_nextId = 1;
    bool m_enabled = false;
    QString m_model;
    QString m_apiKey;
};

} // namespace moodify

