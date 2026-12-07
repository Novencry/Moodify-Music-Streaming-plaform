#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QVector>
#include <QWidget>

class LyricLine;
class QLabel;
class QPropertyAnimation;
class QScrollArea;
class QTimer;
class QVariantAnimation;
class QVBoxLayout;





class LyricsPage : public QWidget
{
    Q_OBJECT
public:
    explicit LyricsPage(QWidget *parent = nullptr, bool embedded = false);

    void setTrack(const Track &track);

signals:
    void closeRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void buildLyrics();
    void applyLyrics(const QString &text, int format, const QString &providerLabel);
    void updateActiveLine(int positionMs);
    void updateWordProgress(int positionMs);
    int estimatedPositionMs() const;
    void applyLineStyle(int index);
    void animateLine(int index);
    int lyricFontSize() const;
    void updateWordTimer();

    Track m_track;
    QColor m_textColor = QColor(0, 0, 0);
    QString m_queryArtist;
    QString m_queryTitle;
    bool m_hasTiming = false;
    QLabel *m_title = nullptr;
    QLabel *m_artist = nullptr;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_container = nullptr;
    QVBoxLayout *m_layout = nullptr;
    QVector<LyricLine *> m_lines;
    QVector<int> m_timestamps;
    QPropertyAnimation *m_scrollAnimation = nullptr;
    QVariantAnimation *m_lineAnimation = nullptr;
    QVariantAnimation *m_entranceAnimation = nullptr;
    QTimer *m_wordTimer = nullptr;
    QElapsedTimer m_positionClock;
    int m_basePositionMs = 0;
    bool m_playing = false;
    int m_animatedLine = -1;
    QString m_fetchedLyrics;
    int m_fetchedFormat = 0;
    bool m_hasFetched = false;
    bool m_lyricaResolved = false;
    bool m_embedded = false;
    int m_activeLine = -1;
};
