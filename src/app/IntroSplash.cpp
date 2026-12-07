#include "IntroSplash.h"

#include "CandleLoader.h"
#include "Theme.h"

#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QResizeEvent>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

IntroSplash::IntroSplash(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::StrongFocus);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(18);
    layout->setAlignment(Qt::AlignCenter);

    auto *title = new QLabel(QStringLiteral("Moodify"), this);
    title->setAlignment(Qt::AlignCenter);
    title->setFont(Theme::font(34, QFont::Black));
    title->setStyleSheet(QStringLiteral("color:#F5F5F7;"));

    auto *subtitle = new QLabel(QStringLiteral("Your music, your mood."), this);
    subtitle->setAlignment(Qt::AlignCenter);
    subtitle->setFont(Theme::font(14));
    subtitle->setStyleSheet(QStringLiteral("color:rgba(245, 245, 247, 170);"));

    m_loader = new CandleLoaderWidget(this);
    m_loader->setFixedSize(432, 288); // 2x the loader's design size

    auto *loaderRow = new QHBoxLayout();
    loaderRow->addStretch(1);
    loaderRow->addWidget(m_loader);
    loaderRow->addStretch(1);

    layout->addWidget(title);
    layout->addWidget(subtitle);
    layout->addLayout(loaderRow);

    m_fadeEffect = new QGraphicsOpacityEffect(this);
    m_fadeEffect->setOpacity(1.0);
    setGraphicsEffect(m_fadeEffect);
}

bool IntroSplash::shouldShow()
{
    return !QSettings().value(QStringLiteral("moodify/introSeen"), false).toBool();
}

void IntroSplash::showIfFirst(QWidget *parent)
{
    if (!parent || !shouldShow())
        return;
    auto *splash = new IntroSplash(parent);
    splash->setGeometry(parent->rect());
    parent->installEventFilter(splash);
    splash->show();
    splash->raise();
    splash->setFocus();
}

bool IntroSplash::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}

void IntroSplash::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_fadeEffect->setOpacity(0.0);
    auto *fade = new QPropertyAnimation(m_fadeEffect, "opacity", this);
    fade->setDuration(350);
    fade->setStartValue(0.0);
    fade->setEndValue(1.0);
    fade->setEasingCurve(Theme::easeOutQuint());
    fade->start(QAbstractAnimation::DeleteWhenStopped);

    // One full candle cycle: last candle starts at 1105ms into its
    // 2600ms loop, so the first complete pass ends at ~3.7s.
    QTimer::singleShot(3750, this, [this] { dismiss(); });
}

void IntroSplash::hideEvent(QHideEvent *event)
{
    QSettings().setValue(QStringLiteral("moodify/introSeen"), true);
    QWidget::hideEvent(event);
    deleteLater();
}

void IntroSplash::dismiss()
{
    if (m_dismissing)
        return;
    m_dismissing = true;
    auto *fade = new QPropertyAnimation(m_fadeEffect, "opacity", this);
    fade->setDuration(300);
    fade->setStartValue(m_fadeEffect->opacity());
    fade->setEndValue(0.0);
    fade->setEasingCurve(Theme::easeOutQuint());
    connect(fade, &QPropertyAnimation::finished, this, [this] { hide(); });
    fade->start(QAbstractAnimation::DeleteWhenStopped);
}

void IntroSplash::mousePressEvent(QMouseEvent *event)
{
    dismiss();
    QWidget::mousePressEvent(event);
}

void IntroSplash::keyPressEvent(QKeyEvent *event)
{
    dismiss();
    QWidget::keyPressEvent(event);
}

void IntroSplash::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    painter.fillRect(rect(), QColor(0, 0, 0, 255));
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

    // Same accent mesh as the idle main-window backdrop, so the
    // intro reads as part of the app rather than a separate card.
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 24, 24);
    QLinearGradient mesh(QPointF(0, 0), QPointF(width(), height()));
    mesh.setColorAt(0.0, Theme::accent().darker(215));
    mesh.setColorAt(0.45, QColor("#2E1B40"));
    mesh.setColorAt(0.75, QColor("#16293A"));
    mesh.setColorAt(1.0, QColor("#10262B"));
    painter.fillPath(path, mesh);

    painter.setPen(QColor(255, 255, 255, 46));
    painter.drawPath(path);
}
