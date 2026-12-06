#pragma once

#include <QAbstractButton>

class QPropertyAnimation;



class ToggleSwitch : public QAbstractButton
{
    Q_OBJECT
    Q_PROPERTY(qreal knobPosition READ knobPosition WRITE setKnobPosition)

public:
    explicit ToggleSwitch(QWidget *parent = nullptr);

    QSize sizeHint() const override { return QSize(46, 26); }
    QSize minimumSizeHint() const override { return QSize(46, 26); }
    qreal knobPosition() const { return m_knobPosition; }
    void setKnobPosition(qreal position);

protected:
    void paintEvent(QPaintEvent *event) override;
    void nextCheckState() override;

private:
    void animateTo(bool checked);

    QPropertyAnimation *m_animation = nullptr;
    qreal m_knobPosition = 0.0;
};
