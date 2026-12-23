#include "AiClient.h"

#include "SecureTokenStore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QUrl>

namespace moodify {
namespace {

constexpr int kRequestTimeoutMs = 15000;

QString normalizedToken(const QString &text)
{
    return text.simplified().trimmed().toLower();
}

QStringList sanitizedTokens(const QJsonValue &value, bool lowerCase, int cap)
{
    QStringList out;
    const auto appendOne = [&out, lowerCase, cap](const QString &raw) {
        QString token = raw.simplified().trimmed();
        if (token.isEmpty() || token.size() > 60)
            return;
        if (lowerCase)
            token = token.toLower();
        for (const QString &existing : out) {
            if (existing.compare(token, Qt::CaseInsensitive) == 0)
                return;
        }
        if (static_cast<int>(out.size()) < cap)
            out.append(token);
    };
    if (value.isArray()) {
        for (const QJsonValue &item : value.toArray())
            appendOne(item.toString());
    } else if (value.isString()) {
        appendOne(value.toString());
    }
    return out;
}

QString greetingForHour(int hourOfDay)
{
    if (hourOfDay >= 5 && hourOfDay < 12)
        return QStringLiteral("Good morning");
    if (hourOfDay >= 12 && hourOfDay < 17)
        return QStringLiteral("Good afternoon");
    if (hourOfDay >= 17 && hourOfDay < 22)
        return QStringLiteral("Good evening");
    return QStringLiteral("Up late tonight");
}

} // namespace

AiClient::AiClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
    reloadConfig();
}

QString AiClient::endpointUrl()
{
    // Groq (cloud, OpenAI-compatible). No localhost/local-model support.
    return QStringLiteral("https://api.groq.com/openai/v1/chat/completions");
}

QString AiClient::speechEndpointUrl()
{
    return QStringLiteral("https://api.groq.com/openai/v1/audio/speech");
}

QString AiClient::ttsModel()
{
    const QString model = QSettings()
                              .value(QStringLiteral("moodify/ai/ttsModel"),
                                     QStringLiteral("canopylabs/orpheus-v1-english"))
                              .toString()
                              .trimmed();
    return model.isEmpty() ? QStringLiteral("canopylabs/orpheus-v1-english") : model;
}

QString AiClient::ttsVoice()
{
    const QString voice = QSettings()
                              .value(QStringLiteral("moodify/ai/ttsVoice"),
                                     QStringLiteral("autumn"))
                              .toString()
                              .trimmed();
    return voice.isEmpty() ? QStringLiteral("autumn") : voice;
}

QJsonObject AiClient::buildSpeechRequestBody(const QString &text, const QString &model,
                                             const QString &voice)
{
    QJsonObject body;
    body.insert(QStringLiteral("model"), model);
    body.insert(QStringLiteral("voice"), voice);
    body.insert(QStringLiteral("response_format"), QStringLiteral("wav"));
    body.insert(QStringLiteral("input"), text.simplified());
    return body;
}

QString AiClient::defaultModel()
{
    return QStringLiteral("openai/gpt-oss-120b");
}

QString AiClient::bakedApiKey()
{
#ifdef MOODIFY_GROQ_API_KEY
    return QStringLiteral(MOODIFY_GROQ_API_KEY);
#else
    return {};
#endif
}

bool AiClient::hasBakedApiKey()
{
    return !bakedApiKey().isEmpty();
}

bool AiClient::isConfigured() const
{
    return m_enabled && m_network && !m_apiKey.trimmed().isEmpty()
        && !m_model.trimmed().isEmpty();
}

void AiClient::reloadConfig()
{
    const QSettings settings;
    // Release builds with a baked shared key default Cloud AI on until
    // the user explicitly turns it off (persisted false wins).
    m_enabled = settings.contains(QStringLiteral("moodify/ai/enabled"))
        ? settings.value(QStringLiteral("moodify/ai/enabled")).toBool()
        : hasBakedApiKey();
    m_model = settings.value(QStringLiteral("moodify/ai/model"), defaultModel())
                  .toString()
                  .trimmed();
    if (m_model.isEmpty())
        m_model = defaultModel();
    m_apiKey = SecureTokenStore::readSecret(QStringLiteral("moodify/ai/apiKey")).trimmed();
    if (m_apiKey.isEmpty())
        m_apiKey = bakedApiKey(); // shared release key; user key above wins
}

QString AiClient::opName(Op op)
{
    switch (op) {
    case Op::DjLines:
        return QStringLiteral("dj-lines");
    case Op::Rerank:
        return QStringLiteral("rerank");
    case Op::Speech:
        return QStringLiteral("speech");
    case Op::DjDataset:
        return QStringLiteral("dj-dataset");
    }
    return QStringLiteral("ai");
}

void AiClient::cancelAll()
{
    const auto replies = m_pending.values();
    m_pending.clear();
    for (QNetworkReply *reply : replies) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

quint64 AiClient::startRequest(Op op, const QString &system, const QString &user, int maxTokens,
                              double temperature)
{
    if (!isConfigured())
        return 0;

    const quint64 id = m_nextId++;
    QNetworkRequest request{QUrl(endpointUrl())};
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/json"));
    request.setRawHeader("Authorization",
                         (QStringLiteral("Bearer ") + m_apiKey.trimmed()).toUtf8());
    request.setRawHeader("Accept", "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0 (Windows)"));
    request.setTransferTimeout(kRequestTimeoutMs);

    const QByteArray payload = QJsonDocument(
                                   buildRequestBody(m_model, system, user, maxTokens, temperature))
                                   .toJson(QJsonDocument::Compact);
    auto *ownedPayload = new QByteArray(payload);
    auto *buffer = new QBuffer(ownedPayload);
    QNetworkReply *reply = m_network->post(request, buffer);
    buffer->setParent(reply);
    m_pending.insert(id, reply);

    connect(reply, &QNetworkReply::finished, this, [this, reply, id, op, ownedPayload] {
        delete ownedPayload;
        m_pending.remove(id);
        const int httpStatus =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QNetworkReply::NetworkError networkError = reply->error();
        const QString errorString = reply->errorString();
        const QByteArray responsePayload =
            networkError == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        reply->deleteLater();

        QString parseError;
        const QString content = contentFromResponse(responsePayload, &parseError);
        if (networkError != QNetworkReply::NoError || httpStatus >= 400 || content.isEmpty()) {
            QString message = parseError.isEmpty() ? errorString : parseError;
            if (httpStatus == 429)
                message = QStringLiteral("Groq free-tier rate limit reached (429). %1")
                              .arg(message);
            else if (httpStatus >= 400)
                message = QStringLiteral("Groq request failed (HTTP %1). %2")
                              .arg(httpStatus)
                              .arg(message);
            if (message.trimmed().isEmpty())
                message = QStringLiteral("Groq request failed.");
            emit aiRequestFailed(id, opName(op), message.trimmed());
            return;
        }

        switch (op) {
        case Op::DjLines: {
            // The candidate tracks are re-derived by the caller from the
            // queue indices embedded in the reply; parseDjLines needs the
            // original list, which startRequest does not retain, so the
            // public requestDjLines() wrapper handles parsing via a
            // dedicated path below. This branch is unreachable for DJ
            // requests (see requestDjLines).
            Q_UNUSED(content);
            emit aiRequestFailed(id, opName(op),
                                 QStringLiteral("DJ line request was not routed."));
            return;
        }
        case Op::Rerank: {
            const QJsonObject object = [&content] {
                QJsonObject parsed;
                jsonObjectFromContent(content, &parsed);
                return parsed;
            }();
            QJsonArray ids = object.value(QStringLiteral("ids")).toArray();
            if (ids.isEmpty())
                ids = object.value(QStringLiteral("indices")).toArray();
            if (ids.isEmpty())
                ids = object.value(QStringLiteral("order")).toArray();
            QVector<int> indices;
            for (const QJsonValue &value : ids) {
                bool ok = false;
                const int index = value.isString() ? value.toString().toInt(&ok)
                                                   : value.toVariant().toInt(&ok);
                if (ok && !indices.contains(index))
                    indices.append(index);
            }
            if (indices.isEmpty()) {
                emit aiRequestFailed(id, opName(op),
                                     QStringLiteral("Could not parse the AI rerank."));
                return;
            }
            emit rerankReady(id, indices);
            return;
        }
        case Op::DjDataset: {
            const QVector<Track> tracks = parseDjSetDataset(content);
            if (tracks.isEmpty()) {
                emit aiRequestFailed(id, opName(op),
                                     QStringLiteral("Could not parse the AI song dataset."));
                return;
            }
            emit djDatasetReady(id, tracks);
            return;
        }
        }
    });
    return id;
}

quint64 AiClient::requestDjLines(const QVector<Track> &tracks, int hourOfDay)
{
    // DJ lines need the original track list to map returned indices back
    // to track keys, so this uses its own request path rather than the
    // generic startRequest() completion handler.
    if (!isConfigured() || tracks.isEmpty())
        return 0;

    QStringList catalogue;
    for (int i = 0; i < tracks.size(); ++i) {
        const Track &track = tracks.at(i);
        catalogue.append(QStringLiteral("%1. \"%2\" by %3 (genre: %4, %5, %6)")
                             .arg(i)
                             .arg(track.title, track.artist,
                                  track.genre.isEmpty() ? QStringLiteral("unknown")
                                                        : track.genre,
                                  track.album.isEmpty() ? QStringLiteral("unknown")
                                                        : track.album,
                                  track.year > 0 ? QString::number(track.year)
                                                 : QStringLiteral("unknown year")));
    }

    const QString system =
        QStringLiteral("You are a radio DJ. Reply with JSON only, no markdown fences, in "
                       "exactly this shape: {\"lines\":[{\"index\":0,\"line\":\"...\"}]}. "
                       "Write one short spoken intro line (under 20 words) per track, "
                       "mentioning the song title and artist. Vary the wording; do not "
                       "repeat the same template and do not use dashes. The time of day is: %1.")
            .arg(greetingForHour(hourOfDay));
    const QString user = QStringLiteral("Tracks:\n%1").arg(catalogue.join(QLatin1Char('\n')));

    const quint64 id = m_nextId++;
    QNetworkRequest request{QUrl(endpointUrl())};
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/json"));
    request.setRawHeader("Authorization",
                         (QStringLiteral("Bearer ") + m_apiKey.trimmed()).toUtf8());
    request.setRawHeader("Accept", "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0 (Windows)"));
    request.setTransferTimeout(kRequestTimeoutMs);
    const QByteArray payload =
        QJsonDocument(buildRequestBody(m_model, system, user, 2048, 0.7))
            .toJson(QJsonDocument::Compact);
    auto *ownedPayload = new QByteArray(payload);
    auto *buffer = new QBuffer(ownedPayload);
    QNetworkReply *reply = m_network->post(request, buffer);
    buffer->setParent(reply);
    m_pending.insert(id, reply);

    connect(reply, &QNetworkReply::finished, this,
            [this, reply, id, tracks, ownedPayload] {
                delete ownedPayload;
                m_pending.remove(id);
                const int httpStatus =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const QNetworkReply::NetworkError networkError = reply->error();
                const QString errorString = reply->errorString();
                const QByteArray responsePayload =
                    networkError == QNetworkReply::NoError ? reply->readAll() : QByteArray();
                reply->deleteLater();
                QString parseError;
                const QString content = contentFromResponse(responsePayload, &parseError);
                if (networkError != QNetworkReply::NoError || httpStatus >= 400
                    || content.isEmpty()) {
                    QString message = parseError.isEmpty() ? errorString : parseError;
                    if (httpStatus == 429)
                        message = QStringLiteral(
                                      "Groq free-tier rate limit reached (429). %1")
                                      .arg(message);
                    emit aiRequestFailed(id, opName(Op::DjLines), message.trimmed());
                    return;
                }
                const QHash<QString, QString> lines = parseDjLines(content, tracks);
                if (lines.isEmpty()) {
                    emit aiRequestFailed(id, opName(Op::DjLines),
                                         QStringLiteral("Could not parse AI DJ lines."));
                    return;
                }
                emit djLinesReady(id, lines);
            });
    return id;
}

quint64 AiClient::requestRerank(const QString &mixName, const QVector<Track> &candidates)
{
    QStringList catalogue;
    for (int i = 0; i < candidates.size(); ++i) {
        const Track &track = candidates.at(i);
        catalogue.append(QStringLiteral("%1. \"%2\" by %3 (genre: %4)")
                             .arg(i)
                             .arg(track.title, track.artist,
                                  track.genre.isEmpty() ? QStringLiteral("unknown")
                                                        : track.genre));
    }
    return startRequest(
        Op::Rerank,
        QStringLiteral("You sequence a \"%1\" playlist. Reply with JSON only, no markdown "
                       "fences, in exactly this shape: {\"ids\":[0,2,1]} using only the "
                       "numbers from the list. Order the tracks from best to weakest fit "
                       "for a listener who liked the local ranking that produced this "
                       "list, favouring variety of artists and a natural listening flow. "
                       "Include every number exactly once.")
            .arg(mixName),
        QStringLiteral("Tracks:\n%1").arg(catalogue.join(QLatin1Char('\n'))), 1024, 0.3);
}

quint64 AiClient::requestSpeech(const QString &text)
{
    const QString clean = text.simplified();
    if (!isConfigured() || clean.isEmpty())
        return 0;

    const quint64 id = m_nextId++;
    QNetworkRequest request{QUrl(speechEndpointUrl())};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Authorization",
                         (QStringLiteral("Bearer ") + m_apiKey.trimmed()).toUtf8());
    request.setRawHeader("Accept", QByteArrayLiteral("audio/wav"));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodify/1.0 (Windows)"));
    request.setTransferTimeout(kRequestTimeoutMs);
    const QByteArray payload = QJsonDocument(
                                   buildSpeechRequestBody(clean, ttsModel(), ttsVoice()))
                                   .toJson(QJsonDocument::Compact);
    auto *ownedPayload = new QByteArray(payload);
    auto *buffer = new QBuffer(ownedPayload);
    QNetworkReply *reply = m_network->post(request, buffer);
    buffer->setParent(reply);
    m_pending.insert(id, reply);

    connect(reply, &QNetworkReply::finished, this, [this, reply, id, ownedPayload] {
        delete ownedPayload;
        m_pending.remove(id);
        const int httpStatus =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QNetworkReply::NetworkError networkError = reply->error();
        const QString errorString = reply->errorString();
        const QByteArray responsePayload =
            networkError == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        reply->deleteLater();
        // WAV responses start with a RIFF header; anything else (JSON
        // error bodies included) is a failure the caller falls back on.
        const bool isWav = responsePayload.size() > 12
            && responsePayload.startsWith(QByteArrayLiteral("RIFF"));
        if (networkError != QNetworkReply::NoError || httpStatus >= 400 || !isWav) {
            QString message = errorString;
            if (httpStatus == 429)
                message = QStringLiteral("Groq speech rate limit reached (429). %1").arg(message);
            else if (httpStatus >= 400)
                message = QStringLiteral("Groq speech failed (HTTP %1). %2")
                              .arg(httpStatus)
                              .arg(message);
            else if (!isWav)
                message = QStringLiteral("Groq speech returned no audio.");
            emit aiRequestFailed(id, opName(Op::Speech), message.trimmed());
            return;
        }
        emit speechReady(id, responsePayload);
    });
    return id;
}

quint64 AiClient::requestDjSetDataset(const QString &seedContext)
{
    if (!isConfigured() || seedContext.trimmed().isEmpty())
        return 0;
    return startRequest(
        Op::DjDataset,
        QStringLiteral("You are a music curator for a radio DJ. Reply with JSON only, no "
                       "markdown fences, in exactly this shape: "
                       "{\"tracks\":[{\"title\":\"...\",\"artist\":\"...\"}]}. "
                       "Suggest 10 real, commercially released songs this listener will "
                       "plausibly love based on the seed context: a mix of similar "
                       "artists, forgotten favorites in their genres, and current hits "
                       "that fit their taste. Do not simply repeat the seed tracks. "
                       "Use exact song titles and artist names as commonly credited."),
        seedContext, 700, 0.7);
}

QString AiClient::contentFromResponse(const QByteArray &payload, QString *error)
{
    if (error)
        *error = QString();
    const QJsonDocument document = QJsonDocument::fromJson(payload);
    if (!document.isObject()) {
        if (error)
            *error = QStringLiteral("Invalid response from Groq.");
        return QString();
    }
    const QJsonObject object = document.object();
    if (object.contains(QStringLiteral("error"))) {
        const QJsonValue errorValue = object.value(QStringLiteral("error"));
        QString message = errorValue.toObject().value(QStringLiteral("message")).toString();
        if (message.isEmpty())
            message = errorValue.toString();
        if (error)
            *error = message.isEmpty() ? QStringLiteral("Groq returned an error.")
                                       : message;
        return QString();
    }
    const QJsonArray choices = object.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        if (error)
            *error = QStringLiteral("Groq returned no choices.");
        return QString();
    }
    const QJsonObject first = choices.first().toObject();
    QString content = first.value(QStringLiteral("message"))
                          .toObject()
                          .value(QStringLiteral("content"))
                          .toString();
    if (content.isEmpty()) {
        content = first.value(QStringLiteral("delta"))
                      .toObject()
                      .value(QStringLiteral("content"))
                      .toString();
    }
    return content;
}

bool AiClient::jsonObjectFromContent(const QString &content, QJsonObject *out)
{
    QString text = content.trimmed();
    if (text.startsWith(QStringLiteral("```"))) {
        const int firstNewline = text.indexOf(QLatin1Char('\n'));
        if (firstNewline >= 0)
            text = text.mid(firstNewline + 1);
        if (text.trimmed().endsWith(QStringLiteral("```")))
            text = text.trimmed().left(text.trimmed().size() - 3);
    }
    const int begin = text.indexOf(QLatin1Char('{'));
    const int end = text.lastIndexOf(QLatin1Char('}'));
    if (begin < 0 || end <= begin)
        return false;
    const QJsonDocument document =
        QJsonDocument::fromJson(text.mid(begin, end - begin + 1).toUtf8());
    if (!document.isObject())
        return false;
    if (out)
        *out = document.object();
    return true;
}

QHash<QString, QString> AiClient::parseDjLines(const QString &content,
                                               const QVector<Track> &tracks)
{
    QHash<QString, QString> lines;
    QJsonObject object;
    if (!jsonObjectFromContent(content, &object))
        return lines;

    QHash<QString, QString> byNormalizedKey;
    for (const Track &track : tracks)
        byNormalizedKey.insert(normalizedToken(trackKey(track)), trackKey(track));

    const auto acceptLine = [&lines](const QString &key, const QString &rawLine) {
        QString line = rawLine.simplified();
        line.replace(QRegularExpression(QStringLiteral("\\s*\\x{2014}\\s*")), QStringLiteral(", "));
        if (key.isEmpty() || line.isEmpty() || line.size() > 200)
            return;
        lines.insert(key, line);
    };

    const QJsonArray array = object.value(QStringLiteral("lines")).toArray();
    for (const QJsonValue &value : array) {
        const QJsonObject entry = value.toObject();
        const QString line = entry.value(QStringLiteral("line")).toString();
        if (entry.contains(QStringLiteral("index"))) {
            const int index = entry.value(QStringLiteral("index")).toVariant().toInt();
            if (index >= 0 && index < tracks.size())
                acceptLine(trackKey(tracks.at(index)), line);
            continue;
        }
        const QString key = entry.value(QStringLiteral("key")).toString().trimmed();
        const QString canonical = byNormalizedKey.value(normalizedToken(key));
        if (!canonical.isEmpty())
            acceptLine(canonical, line);
    }

    // Tolerate a plain {"Artist|Title":"line"} mapping as well.
    if (lines.isEmpty()) {
        for (auto it = object.begin(); it != object.end(); ++it) {
            const QString canonical = byNormalizedKey.value(normalizedToken(it.key()));
            if (!canonical.isEmpty() && it.value().isString())
                acceptLine(canonical, it.value().toString());
        }
    }
    return lines;
}

QVector<Track> AiClient::parseDjSetDataset(const QString &content)
{
    QJsonObject object;
    if (!jsonObjectFromContent(content, &object))
        return {};
    QVector<Track> tracks;
    QSet<QString> seen;
    for (const QJsonValue &value : object.value(QStringLiteral("tracks")).toArray()) {
        if (static_cast<int>(tracks.size()) >= 24)
            break;
        const QJsonObject item = value.toObject();
        Track track;
        track.title = item.value(QStringLiteral("title")).toString().trimmed();
        track.artist = item.value(QStringLiteral("artist")).toString().trimmed();
        if (track.title.isEmpty() || track.artist.isEmpty())
            continue;
        const QString key = track.artist.toLower() + QLatin1Char('|')
            + track.title.toLower();
        if (seen.contains(key))
            continue;
        seen.insert(key);
        tracks.append(track);
    }
    return tracks;
}

QVector<int> AiClient::parseRerankIndices(const QString &content, int candidateCount)
{
    QVector<int> indices;
    QJsonObject object;
    if (!jsonObjectFromContent(content, &object) || candidateCount <= 0)
        return indices;
    QJsonArray array = object.value(QStringLiteral("ids")).toArray();
    if (array.isEmpty())
        array = object.value(QStringLiteral("indices")).toArray();
    if (array.isEmpty())
        array = object.value(QStringLiteral("order")).toArray();
    for (const QJsonValue &value : array) {
        bool ok = false;
        const int index = value.isString() ? value.toString().toInt(&ok)
                                           : value.toVariant().toInt(&ok);
        if (!ok || index < 0 || index >= candidateCount || indices.contains(index))
            continue;
        indices.append(index);
        if (static_cast<int>(indices.size()) >= candidateCount)
            break;
    }
    return indices;
}

QJsonObject AiClient::buildRequestBody(const QString &model, const QString &system,
                                       const QString &user, int maxTokens, double temperature)
{
    QJsonObject body;
    body.insert(QStringLiteral("model"), model);
    body.insert(QStringLiteral("temperature"), temperature);
    body.insert(QStringLiteral("max_tokens"), maxTokens);
    QJsonArray messages;
    const auto message = [](const QString &role, const QString &text) {
        QJsonObject entry;
        entry.insert(QStringLiteral("role"), role);
        entry.insert(QStringLiteral("content"), text);
        return entry;
    };
    messages.append(message(QStringLiteral("system"), system));
    messages.append(message(QStringLiteral("user"), user));
    body.insert(QStringLiteral("messages"), messages);
    return body;
}

} // namespace moodify
