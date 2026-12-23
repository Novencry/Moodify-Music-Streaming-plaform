#pragma once

#include "Theme.h"
#include "Track.h"

#include <QColor>
#include <QPixmap>
#include <QWidget>

class QEnterEvent;
class QContextMenuEvent;
class QPainter;
class QVariantAnimation;
namespace moodify {
struct AppContext;
}

struct CardData {
    enum Kind { Playlist, Album, Artist, Song };
    QString title;
    QString subtitle;
    QString coverKey;
    QColor color1;
    QColor color2;
    bool circular = false;
    int id = -1;
    Kind kind = Album;
    Track representative;
    // Routing for user-owned content, which SampleData ids cannot
    // express: "local" (id = LocalLibrary playlist id), "spotify"
    // (externalId = Spotify playlist id), "liked" (LocalLibrary
    // liked songs). Empty = legacy sample-data routing via id/kind.
    QString externalKind;
    QString externalId;
    // Mix cards: the title sits on a band of this color across the cover
    // and the subtitle gets two lines below it.
    QColor band;
};



class MediaCardWidget : public QWidget
{
    Q_OBJECT
public:
    explicit MediaCardWidget(moodify::AppContext &context, QWidget *parent = nullptr);

    void setData(const CardData &data);
    const CardData &data() const { return m_data; }
    void setFixedCardSize(const QSize &size);

    QSize sizeHint() const override { return m_cardSize; }

signals:
    void activated();
    void playRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void changeEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    QRect coverRect() const;
    QRect playButtonRect() const;
    void paintBand(QPainter &painter, const QRect &cover) const;
    void animateHover(bool hovered);
    void animatePress(bool pressed);
    void resetPress();

    moodify::AppContext &m_context;
    CardData m_data;
    QPixmap m_coverCache;
    int m_coverCacheSize = -1;
    QSize m_cardSize = QSize(176, 228 + Theme::scaled(38) - 38);
    bool m_hover = false;
    qreal m_hoverProgress = 0.0;
    QVariantAnimation *m_hoverAnimation = nullptr;
    // Android library press feedback: the card scales to 0.96 while pressed.
    qreal m_pressProgress = 0.0;
    QVariantAnimation *m_pressAnimation = nullptr;
};
