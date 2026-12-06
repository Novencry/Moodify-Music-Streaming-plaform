#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QString>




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
    void fetch(const QString &artist, const QString &title, const QString &album = {},
               int durationSec = 0, const QString &videoId = {});

signals:
    void lyricsReady(const QString &artist, const QString &title, const QString &lyrics,
                     bool synced, const QString &provider);
    void lyricsFailed(const QString &artist, const QString &title, const QString &error);

private:
    QNetworkAccessManager *m_net = nullptr;
    QString m_baseUrl = QStringLiteral("http://127.0.0.1:9999");
    QString m_apiKey;
    bool m_translate = false;
    bool m_romanize = false;
    QString m_language = QStringLiteral("en");
};

} // namespace moodify

