#pragma once

#include "MediaCardWidget.h"

#include <QPixmap>
#include <QWidget>

class QEnterEvent;
class QContextMenuEvent;
class QMouseEvent;
class QVariantAnimation;
namespace moodify {
struct AppContext;
}


class QuickPickCard : public QWidget
{
    Q_OBJECT
public:
    explicit QuickPickCard(moodify::AppContext &context, QWidget *parent = nullptr);

    void setData(const CardData &data);
    QSize sizeHint() const override { return QSize(280, 64); }
    static constexpr int kMinWidth = 150;
    QSize minimumSizeHint() const override { return QSize(kMinWidth, 64); }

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
    QRect playButtonRect() const;
    void animateHover(bool hovered);
    void animatePress(bool pressed);
    void resetPress();

    moodify::AppContext &m_context;
    CardData m_data;
    QPixmap m_coverCache;
    int m_coverCacheSize = -1;
    bool m_hover = false;
    qreal m_hoverProgress = 0.0;
    QVariantAnimation *m_hoverAnimation = nullptr;
    qreal m_pressProgress = 0.0;
    QVariantAnimation *m_pressAnimation = nullptr;
};
