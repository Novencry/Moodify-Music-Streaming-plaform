#pragma once

#include <QColor>
#include <QPixmap>
#include <QWidget>

class QEnterEvent;
class QMouseEvent;
class QVariantAnimation;
namespace moodify {
struct AppContext;
}



class BrowseTile : public QWidget
{
    Q_OBJECT
public:
    explicit BrowseTile(moodify::AppContext &context, QWidget *parent = nullptr);

    void setCategory(const QString &title, const QColor &color, const QString &coverKey);
    QSize sizeHint() const override { return QSize(220, 110); }
    QSize minimumSizeHint() const override { return QSize(160, 96); }

signals:
    void clicked(const QString &category);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void animateHover(bool hovered);
    void animatePress(bool pressed);
    void resetPress();

    moodify::AppContext &m_context;
    QString m_title;
    QString m_coverKey;
    QPixmap m_coverCache;
    int m_coverCacheSize = -1;
    QColor m_color = QColor("#282828");
    bool m_hover = false;
    qreal m_hoverProgress = 0.0;
    QVariantAnimation *m_hoverAnimation = nullptr;
    qreal m_pressProgress = 0.0;
    QVariantAnimation *m_pressAnimation = nullptr;
};
