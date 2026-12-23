#pragma once

#include "TopMixes.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

#include <functional>

class QNetworkAccessManager;
class QUrl;

namespace moodify {

// Looks up artists' photo and radio (Deezer) and genre (Apple), both
// without a key, and keeps the answers on disk for a week. Artists are
// fetched one at a time: Apple limits how often it can be asked.
class ArtistCatalog : public QObject
{
    Q_OBJECT
public:
    ArtistCatalog(QNetworkAccessManager *network, const QString &filePath, QObject *parent = nullptr);

    void ensure(const QStringList &artists);
    const QHash<QString, ArtistFacts> &facts() const { return m_facts; }

    static QString parseGenre(const QByteArray &itunesReply, const QString &artist);

signals:
    // Everything asked for has been looked up and something is new.
    void updated();

private:
    void fetchNext();
    void fetchRadio(const QString &artist, const QString &deezerId, ArtistFacts facts);
    void fetchGenre(const QString &artist, ArtistFacts facts);
    void get(const QUrl &url, const std::function<void(const QByteArray &)> &done);
    void load();
    void save() const;

    QNetworkAccessManager *m_network = nullptr;
    QString m_filePath;
    QHash<QString, ArtistFacts> m_facts;
    QStringList m_queue;
    QSet<QString> m_failed; // not asked again until the next start
    bool m_busy = false;
    bool m_changed = false;
};

} // namespace moodify
