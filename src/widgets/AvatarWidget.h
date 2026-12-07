#pragma once

#include <QColor>
#include <QPixmap>
#include <QWidget>

class QEnterEvent;



class AvatarWidget : public QWidget
{
    Q_OBJECT
public:
    explicit AvatarWidget(QWidget *parent = nullptr);

    void setIdentity(const QString &name, const QColor &color1, const QColor &color2);
    void setAvatar(const QPixmap &avatar);
    QSize sizeHint() const override { return QSize(140, 140); }
    QSize minimumSizeHint() const override { return QSize(56, 56); }

signals:
    void avatarChanged(const QPixmap &avatar);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QPixmap m_avatar;
    QPixmap m_scaledAvatar;
    QSize m_scaledAvatarForSize;
    QString m_name;
    QColor m_color1 = QColor("#7B4DFF");
    QColor m_color2 = QColor("#FF5DA2");
    bool m_hover = false;
};
