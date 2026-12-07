#pragma once

#include <QWidget>

class CandleLoaderWidget;
class QGraphicsOpacityEffect;

// First-launch intro: a full-window overlay (accent-mesh backdrop
// matching the app's idle window backdrop) with the app name and the
// Uiverse candle loader. Plays exactly one candle animation cycle
// (~3.7s including the stagger), fades out, and is shown only once
// (persisted via moodify/introSeen). Any click/keypress skips it.
class IntroSplash : public QWidget
{
    Q_OBJECT
public:
    explicit IntroSplash(QWidget *parent = nullptr);

    static bool shouldShow();
    static void showIfFirst(QWidget *parent);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void dismiss();

    CandleLoaderWidget *m_loader = nullptr;
    QGraphicsOpacityEffect *m_fadeEffect = nullptr;
    bool m_dismissing = false;
};
