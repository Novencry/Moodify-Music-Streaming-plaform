#pragma once

#include <QHash>
#include <QObject>
#include <QString>




class QNetworkReply;
class QNetworkAccessManager;

namespace moodify {
class LyricaClient : public QObject {
    Q_OBJECT
public:
    explicit LyricaClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void setBaseUrl(const QString &url);
    void setApiKey(const QString &apiKey);
    void setTranslate(bool enabled);
    void setRomanize(bool enabled);
    void setTargetLanguage(const QString &language);
    bool translate() const { return m_translate; }
    bool romanize() const { return m_romanize; }
    QString targetLanguage() const { return m_language; }
    void fetch(const QString &artist, const QString &title, const QString &album = {},
               int durationSec = 0, const QString &videoId = {});

signals:
    void lyricsReady(const QString &artist, const QString &title, const QString &lyrics,
                     bool synced, const QString &provider);
    void lyricsFailed(const QString &artist, const QString &title, const QString &error);

private:
    struct CacheEntry {
        QString lyrics;
        bool synced = false;
        QString provider;
    };

    void abortCurrentReply();

    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_currentReply = nullptr;
    quint64 m_generation = 0;
    QHash<QString, CacheEntry> m_cache;
    QString m_baseUrl = QStringLiteral("http://127.0.0.1:9999");
    QString m_apiKey;
    bool m_translate = false;
    bool m_romanize = false;
    QString m_language = QStringLiteral("en");
};

} // namespace moodify

