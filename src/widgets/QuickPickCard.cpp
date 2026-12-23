#include "QuickPickCard.h"
#include "CardKeyboard.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Theme.h"
#include "TrackMenu.h"
#include "TwoLineText.h"

#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QVariantAnimation>


using namespace moodify;
QuickPickCard::QuickPickCard(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    setCursor(Qt::PointingHandCursor);
    CardKeyboard::enable(this);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(Theme::scaled(64));

    m_hoverAnimation = new QVariantAnimation(this);
    m_hoverAnimation->setDuration(190);
    m_hoverAnimation->setEasingCurve(Theme::easeOutQuint());
    connect(m_hoverAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_hoverProgress = value.toReal();
                update();
            });

    m_pressAnimation = new QVariantAnimation(this);
    m_pressAnimation->setDuration(180);
    m_pressAnimation->setEasingCurve(Theme::easeOutQuint());
    connect(m_pressAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_pressProgress = value.toReal();
                update();
            });
    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (key == m_data.coverKey
                    || key == ArtworkCache::keyFor(m_data.representative)) {
                    m_coverCache = QPixmap();
                    m_coverCacheSize = -1;
                    update();
                }
            });
}

void QuickPickCard::animateHover(bool hovered)
{
    m_hoverAnimation->stop();
    m_hoverAnimation->setDuration(
        Theme::scaledDuration(190, m_hoverProgress, hovered ? 1.0 : 0.0));
    m_hoverAnimation->setStartValue(m_hoverProgress);
    m_hoverAnimation->setEndValue(hovered ? 1.0 : 0.0);
    m_hoverAnimation->start();
}

void QuickPickCard::animatePress(bool pressed)
{
    if (!m_pressAnimation)
        return;
    m_pressAnimation->stop();
    m_pressAnimation->setDuration(
        Theme::scaledDuration(180, m_pressProgress, pressed ? 1.0 : 0.0));
    m_pressAnimation->setStartValue(m_pressProgress);
    m_pressAnimation->setEndValue(pressed ? 1.0 : 0.0);
    m_pressAnimation->start();
}

void QuickPickCard::setData(const CardData &data)
{
    m_data = data;
    setToolTip(data.title);
    setAccessibleName(data.title);
    m_context.artworkCache.requestArtwork(data.representative);
    m_context.artworkCache.registerInterest(ArtworkCache::keyFor(data.representative), this);
    m_coverCache = QPixmap();
    m_coverCacheSize = -1;
    update();
}

QRect QuickPickCard::playButtonRect() const
{
    return QRect(width() - 52, height() / 2 - 20, 40, 40);
}

void QuickPickCard::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    // Android list-card press feedback: scale to 0.98 while pressed.
    const qreal pressScale = 1.0 - 0.02 * m_pressProgress;
    if (pressScale < 0.999) {
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(pressScale, pressScale);
        painter.translate(-width() / 2.0, -height() / 2.0);
    }

    const qreal hover = m_hoverProgress;
    const QColor cardColor = Theme::card();
    const QColor hoverColor = Theme::hover();
    const QColor baseColor(
        int(cardColor.red() + (hoverColor.red() - cardColor.red()) * hover),
        int(cardColor.green() + (hoverColor.green() - cardColor.green()) * hover),
        int(cardColor.blue() + (hoverColor.blue() - cardColor.blue()) * hover),
        int(cardColor.alpha() + (hoverColor.alpha() - cardColor.alpha()) * hover));
    // Frosted glass: vertical gradient with a specular top edge.
    QColor topColor = baseColor.lighter(112);
    topColor.setAlpha(qMin(255, baseColor.alpha() + 16));
    QLinearGradient glass(rect().topLeft(), rect().bottomLeft());
    glass.setColorAt(0.0, topColor);
    glass.setColorAt(1.0, baseColor);
    QPainterPath cardShape;
    cardShape.addRoundedRect(QRectF(rect()).adjusted(0, 0, -1, -1), Theme::minimal() ? 4 : 16, Theme::minimal() ? 4 : 16);
    painter.setPen(Qt::NoPen);
    if (Theme::minimal()) {
        painter.fillPath(cardShape, baseColor);
    } else {
        painter.fillPath(cardShape, glass);
        painter.setPen(QColor(255, 255, 255, 26));
        painter.drawLine(rect().left() + 10, rect().top() + 1, rect().right() - 10,
                         rect().top() + 1);
    }
    painter.setPen(Qt::NoPen);

    const QRect cover(0, 0, height(), height());
    QPainterPath clip;
    clip.addRect(QRectF(cover));
    clip = clip.intersected(cardShape);
    painter.save();
    painter.setClipPath(clip);
    const int requestedSize = qMax(64, cover.width());
    if (m_coverCache.isNull() || m_coverCacheSize != requestedSize) {
        m_coverCache = Theme::cover(m_data.coverKey, m_data.color1, m_data.color2,
                                    requestedSize);
        m_coverCacheSize = requestedSize;
    }
    painter.drawPixmap(cover, m_coverCache);
    painter.restore();

    const int textX = cover.right() + 12;
    const int textWidth = width() - textX - int(12 + hover * 52);
    painter.setFont(Theme::font(14, QFont::DemiBold));
    painter.setPen(Theme::text());
    if (m_data.subtitle.isEmpty()) {
        // A playlist or artist tile: the title alone, on up to two lines.
        drawTwoLines(painter, QRect(textX, 0, textWidth, height()), Qt::AlignVCenter, m_data.title);
    } else {
        painter.drawText(QRect(textX, Theme::scaled(12), textWidth, Theme::scaled(20)), Qt::AlignLeft | Qt::AlignVCenter,
                         painter.fontMetrics().elidedText(m_data.title, Qt::ElideRight, textWidth));
        painter.setFont(Theme::font(12));
        painter.setPen(Theme::muted());
        painter.drawText(QRect(textX, Theme::scaled(35), textWidth, Theme::scaled(18)), Qt::AlignLeft | Qt::AlignVCenter,
                         painter.fontMetrics().elidedText(m_data.subtitle, Qt::ElideRight, textWidth));
    }

    if (hover > 0.01) {
        const QRect fullButton = playButtonRect();
        const int diameter = qMax(8, int(fullButton.width() * (0.65 + 0.35 * hover)));
        const QRect button(fullButton.center().x() - diameter / 2,
                           fullButton.center().y() - diameter / 2 + int((1.0 - hover) * 6),
                           diameter, diameter);
        painter.save();
        painter.setOpacity(hover);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 240));
        painter.drawEllipse(button);
        const QPixmap icon = Theme::iconPixmap(QStringLiteral("play"), Qt::black, 18);
        painter.drawPixmap(button.center() - QPoint(icon.width() / 2, icon.height() / 2), icon);
        painter.restore();
    }
    CardKeyboard::paintFocusRing(this, painter, Theme::corner(10));
}

void QuickPickCard::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    animateHover(true);
    QWidget::enterEvent(event);
}

void QuickPickCard::leaveEvent(QEvent *event)
{
    m_hover = false;
    animateHover(false);
    QWidget::leaveEvent(event);
}

void QuickPickCard::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        animatePress(true);
    QWidget::mousePressEvent(event);
}

void QuickPickCard::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        animatePress(false);
        const QPointer<QuickPickCard> self(this);
        const QPoint pos = event->position().toPoint();
        if (!rect().contains(pos)) {
            // Dragged off the card before releasing: no click.
        } else if (m_hover && playButtonRect().contains(pos)) {
            emit playRequested();
        } else {
            emit activated();
        }
        if (!self)
            return;
    }
    QWidget::mouseReleaseEvent(event);
}

void QuickPickCard::keyPressEvent(QKeyEvent *event)
{
    if (CardKeyboard::isActivationKey(event))
        emit activated();
    else
        QWidget::keyPressEvent(event);
}

// A press can end without a release reaching this widget (hidden,
// window deactivated mid-press): drop the pressed scale then.
void QuickPickCard::resetPress()
{
    if (m_pressAnimation)
        m_pressAnimation->stop();
    if (m_pressProgress != 0.0) {
        m_pressProgress = 0.0;
        update();
    }
}

void QuickPickCard::hideEvent(QHideEvent *event)
{
    resetPress();
    QWidget::hideEvent(event);
}

void QuickPickCard::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange && !isActiveWindow())
        resetPress();
    QWidget::changeEvent(event);
}

void QuickPickCard::contextMenuEvent(QContextMenuEvent *event)
{
    if (!m_data.representative.title.isEmpty())
        TrackMenus::show(m_context, this, m_data.representative, event->globalPos());
}
