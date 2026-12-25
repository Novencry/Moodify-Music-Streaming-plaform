#include "LyricsPage.h"

#include "AppContext.h"
#include "Backend.h"
#include "LyricaClient.h"
#include "LyricsBackdrop.h"

#include "Theme.h"

#include <QGraphicsOpacityEffect>
#include <QHideEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QShowEvent>
#include <QTimer>
#include <QVariantAnimation>

void LyricsPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_translateButton->setChecked(m_context.backend.lyrica()->translate()); // also in Settings
    updateWordTimer();
    updateBackdropMotion();
    pokeChrome();
}

void LyricsPage::hideEvent(QHideEvent *event)
{
    if (m_wordTimer)
        m_wordTimer->stop();
    if (m_backdrop)
        m_backdrop->release();
    if (m_chromeTimer)
        m_chromeTimer->stop();
    QWidget::hideEvent(event);
}

void LyricsPage::mouseMoveEvent(QMouseEvent *event)
{
    pokeChrome();
    QWidget::mouseMoveEvent(event);
}

bool LyricsPage::eventFilter(QObject *watched, QEvent *event)
{
    // Mouse movement over the lyric viewport does not reach this
    // widget's mouseMoveEvent (the scroll area sits in between), so
    // watch the viewport directly to keep the header awake.
    if (watched == m_scroll->viewport() && event->type() == QEvent::MouseMove)
        pokeChrome();
    return QWidget::eventFilter(watched, event);
}

void LyricsPage::pokeChrome()
{
    if (m_embedded || !isVisible())
        return;
    if (!m_chromeVisible)
        setChromeOpacity(1.0);
    if (m_chromeTimer)
        m_chromeTimer->start();
}

void LyricsPage::setChromeOpacity(qreal opacity)
{
    if (!m_header)
        return;
    m_chromeVisible = opacity > 0.05;
    m_header->setAttribute(Qt::WA_TransparentForMouseEvents, !m_chromeVisible);
    if (m_chromeAnim) {
        m_chromeAnim->stop();
        delete m_chromeAnim;
        m_chromeAnim = nullptr;
    }
    const qreal from = m_headerEffect ? m_headerEffect->opacity() : opacity;
    if (qAbs(from - opacity) < 0.01) {
        if (m_headerEffect)
            m_headerEffect->setOpacity(opacity);
        return;
    }
    auto *anim = new QVariantAnimation(this);
    anim->setStartValue(from);
    anim->setEndValue(opacity);
    anim->setDuration(320);
    anim->setEasingCurve(Theme::easeOutQuint());
    connect(anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        if (m_headerEffect)
            m_headerEffect->setOpacity(value.toReal());
    });
    connect(anim, &QVariantAnimation::finished, this, [this, anim] {
        if (m_chromeAnim == anim)
            m_chromeAnim = nullptr;
        anim->deleteLater();
    });
    m_chromeAnim = anim;
    anim->start();
}

void LyricsPage::updateBackdropMotion()
{
    if (m_backdrop)
        m_backdrop->setMoving(isVisible() && m_playing);
}

void LyricsPage::paintEvent(QPaintEvent *event)
{
    if (!m_backdrop) {
        QWidget::paintEvent(event);
        return;
    }
    QPainter painter(this);
    m_backdrop->paint(painter);
}
