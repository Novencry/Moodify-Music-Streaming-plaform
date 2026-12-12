#pragma once

#include <QPixmap>
#include <QWidget>

class QEnterEvent;
class QMouseEvent;
class QVariantAnimation;
namespace moodify {
struct AppContext;
}



class CoverWidget : public QWidget
{
    Q_OBJECT
public:
    explicit CoverWidget(moodify::AppContext &context, QWidget *parent = nullptr);

    void setCover(const QPixmap &cover);
    void setCover(const QString &key, const QColor &color1, const QColor &color2);
    void setCircular(bool circular);
    void setCornerRadius(int radius);
    void setHoverPlayEnabled(bool enabled);

    QSize sizeHint() const override { return QSize(160, 160); }
    QSize minimumSizeHint() const override { return QSize(32, 32); }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    QRect playButtonRect() const;
    void animateHover(bool hovered);
    void animatePress(bool pressed);
    void resetPress();

    moodify::AppContext &m_context;
    QPixmap m_cover;
    // Key passed to setCover(key, ...); paint re-queries the artwork cache
    // for it so late-loading (or evicted-then-refetched) artwork replaces
    // the placeholder snapshot instead of being stuck on it.
    QString m_coverKey;

    qreal m_coverFade = 1.0;
    QVariantAnimation *m_coverFadeAnimation = nullptr;



    QPixmap m_scaledCover;
    QSize m_scaledForSize;
    // Cache for the live-artwork scale in paintEvent (keyed by the
    // source pixmap's cacheKey + bucket size): without it every
    // repaint — including each hover-animation frame — re-ran a
    // SmoothTransformation scale of the full artwork.
    QPixmap m_liveScaledCover;
    QSize m_liveScaledForSize;
    qint64 m_liveCacheKey = 0;
    bool m_circular = false;
    // Android list-thumbnail radius (10dp); grid/player callers pass 16.
    int m_radius = 10;
    bool m_hoverPlay = false;
    bool m_hover = false;
    qreal m_hoverProgress = 0.0;
    QVariantAnimation *m_hoverAnimation = nullptr;
    qreal m_pressProgress = 0.0;
    QVariantAnimation *m_pressAnimation = nullptr;
};
