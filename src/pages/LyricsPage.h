#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QPixmap>
#include <QVector>
#include <QWidget>

class CoverWidget;
class LyricLine;
class WaveLoaderWidget;
class QGraphicsOpacityEffect;
class QLabel;
class QMouseEvent;
class QPaintEvent;
class QPropertyAnimation;
class QResizeEvent;
class QScrollArea;
class QTimer;
class QToolButton;
class QVariantAnimation;
class QVBoxLayout;
namespace moodify {
struct AppContext;
}



class LyricsPage : public QWidget
{
    Q_OBJECT
public:
    explicit LyricsPage(moodify::AppContext &context, QWidget *parent = nullptr,
                    bool embedded = false);

    void setTrack(const Track &track);

signals:
    void closeRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildLyrics();
    void applyLyrics(const QString &text, int format, const QString &providerLabel);
    void updateActiveLine(int positionMs);
    void updateWordProgress(int positionMs);
    int estimatedPositionMs() const;
    void applyLineStyle(int index);
    void animateLine(int index);
    // Interlude (instrumental gap) handling: the playhead is past the
    // current line's vocal end and the next line is still seconds
    // away. A single WaveLoaderWidget is moved into the lyric flow
    // at that gap (intro = before line 0, outro = after the last
    // line) and scrolled to center, like an active line.
    bool interludeAfterAt(int positionMs, int activeLine, int &afterIndex) const;
    int vocalEndEstimate(int lineIndex, int nextStartMs) const;
    void updateInterlude(int positionMs, int activeLine);
    void scrollToCenter(QWidget *widget);
    int lyricFontSize() const;
    void updateWordTimer();
    // ivLyrics-style immersive backdrop (page mode only; the embedded
    // instance paints over FullscreenPlayer's identical backdrop).
    void refreshBackground();
    void updateBlobTimer();
    // Floating header that fades away while idle, like ivLyrics'
    // hover-revealed toolbar. pokeChrome() shows it and re-arms the timer.
    void pokeChrome();
    void setChromeOpacity(qreal opacity);

    moodify::AppContext &m_context;
    Track m_track;
    QColor m_textColor = QColor(255, 255, 255);
    QString m_queryArtist;
    QString m_queryTitle;
    bool m_hasTiming = false;
    QLabel *m_title = nullptr;
    QLabel *m_artist = nullptr;
    CoverWidget *m_coverThumb = nullptr;
    QWidget *m_header = nullptr;
    QToolButton *m_translateButton = nullptr;
    QGraphicsOpacityEffect *m_headerEffect = nullptr;
    QVariantAnimation *m_chromeAnim = nullptr;
    QTimer *m_chromeTimer = nullptr;
    bool m_chromeVisible = true;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_container = nullptr;
    QVBoxLayout *m_layout = nullptr;
    QVector<LyricLine *> m_lines;
    QVector<int> m_timestamps;
    // Per-line word timings as (startMs, charOffset) pairs, parallel to
    // m_lines, empty for lines whose source only carries line timing
    // (plain LRC). Char offsets index into the line's simplified text.
    QVector<QVector<QPair<int, int>>> m_wordTimings;
    // Per-line vocal end from the source (TTML <p end>); 0 = unknown,
    // the next line's start is used instead.
    QVector<int> m_lineEnds;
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
    int m_pendingFetches = 0;
    bool m_lyricaResolved = false;
    bool m_embedded = false;
    int m_activeLine = -1;
    int m_appliedFontSize = 0;
    // The one interlude loader, reinserted at whichever gap the
    // playhead is in; m_interludeAfter is the line it follows (-1 =
    // intro, before the first line), valid while m_inInterlude.
    WaveLoaderWidget *m_interludeLoader = nullptr;
    bool m_inInterlude = false;
    int m_interludeAfter = -1;

    // Backdrop state (unused when embedded).
    QPixmap m_bgCurrent;
    QPixmap m_bgPrevious;
    qreal m_bgFade = 1.0;
    QVariantAnimation *m_bgFadeAnim = nullptr;
    QTimer *m_bgDebounce = nullptr;
    QTimer *m_blobTimer = nullptr;
    // Moves only together with a full repaint: a child repainting on its
    // own would otherwise show the glows elsewhere than the page around it.
    qreal m_blobSeconds = 0.0;
    quint64 m_bgGeneration = 0;
};
