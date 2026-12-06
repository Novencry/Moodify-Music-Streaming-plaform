#pragma once

#include <QWidget>

class QLineEdit;
class QToolButton;
class QMouseEvent;



class TitleBar : public QWidget
{
    Q_OBJECT
public:
    explicit TitleBar(QWidget *parent = nullptr);

    QLineEdit *searchEdit() const { return m_search; }
    void setBackEnabled(bool enabled);
    void setForwardEnabled(bool enabled);

signals:
    void backClicked();
    void forwardClicked();
    void homeClicked();
    void searchChanged(const QString &text);
    void profileActionRequested(const QString &action);
    void friendActivityToggled(bool enabled);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QToolButton *makeButton(const QString &iconName, const QString &tooltip, int size = 16);
    void buildProfileMenu();
    void buildNotificationsMenu();
    void updateMaximizeIcon();

    QLineEdit *m_search = nullptr;
    QToolButton *m_back = nullptr;
    QToolButton *m_forward = nullptr;
    QToolButton *m_friends = nullptr;
    QToolButton *m_maximize = nullptr;
};
