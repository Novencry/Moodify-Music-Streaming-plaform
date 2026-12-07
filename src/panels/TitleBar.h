#pragma once

#include <QWidget>

class QAction;
class QEvent;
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
    void themeModeChanged();

protected:
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QToolButton *makeButton(const QString &iconName, const QString &tooltip, int size = 16);
    void buildProfileMenu();
    void buildNotificationsMenu();
    void updateMaximizeIcon();
    void refreshThemeButton();

    QLineEdit *m_search = nullptr;
    QAction *m_searchAction = nullptr;
    QToolButton *m_back = nullptr;
    QToolButton *m_forward = nullptr;
    QToolButton *m_friends = nullptr;
    QToolButton *m_themeButton = nullptr;
    QToolButton *m_maximize = nullptr;
};
