#include "EqualizerPage.h"
#include "AppContext.h"

#include "Backend.h"
#include "Theme.h"

#include <QHideEvent>
#include <QShowEvent>

#include <QComboBox>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace moodify;

namespace {

// dB range of the graph; matches the old dialog's slider range.
constexpr double kMaxGainDb = 12.0;

QString formatDb(double db)
{
    return QString::asprintf("%+.1f dB", db);
}

QString freqLabel(int freq)
{
    return freq >= 1000 ? QStringLiteral("%1K").arg(freq / 1000)
                        : QString::number(freq);
}

QString freqLongLabel(int freq)
{
    return freq >= 1000 ? QStringLiteral("%1 kHz").arg(freq / 1000.0, 0, 'f', -1)
                        : QStringLiteral("%1 Hz").arg(freq);
}

QColor mixColor(const QColor &a, const QColor &b, qreal t)
{
    return QColor(int(a.red() + (b.red() - a.red()) * t),
                  int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t),
                  int(a.alpha() + (b.alpha() - a.alpha()) * t));
}

// Catmull-Rom spline through the points, sampled as a polyline path.
QPainterPath smoothCurve(const QVector<QPointF> &points)
{
    QPainterPath path;
    if (points.isEmpty())
        return path;
    path.moveTo(points.first());
    if (points.size() == 1)
        return path;

    const int segments = 14;
    for (int i = 0; i + 1 < points.size(); ++i) {
        const QPointF p0 = points[qMax(0, i - 1)];
        const QPointF p1 = points[i];
        const QPointF p2 = points[i + 1];
        const QPointF p3 = points[qMin(int(points.size()) - 1, i + 2)];
        for (int s = 1; s <= segments; ++s) {
            const double t = double(s) / segments;
            const double t2 = t * t;
            const double t3 = t2 * t;
            const QPointF pt(
                0.5 * (2.0 * p1.x() + (-p0.x() + p2.x()) * t
                       + (2.0 * p0.x() - 5.0 * p1.x() + 4.0 * p2.x() - p3.x()) * t2
                       + (-p0.x() + 3.0 * p1.x() - 3.0 * p2.x() + p3.x()) * t3),
                0.5 * (2.0 * p1.y() + (-p0.y() + p2.y()) * t
                       + (2.0 * p0.y() - 5.0 * p1.y() + 4.0 * p2.y() - p3.y()) * t2
                       + (-p0.y() + 3.0 * p1.y() - 3.0 * p2.y() + p3.y()) * t3));
            path.lineTo(pt);
        }
    }
    return path;
}

} // namespace

// Preset dropdown that always opens *below* the combo (Qt flips it above
// the combo when it thinks the popup won't fit underneath, which covers
// the header area) and animates in with the app's fade/slide language:
// 180ms ease-out fade + a short downward slide into place.
class EqPresetCombo : public QComboBox
{
public:
    explicit EqPresetCombo(QWidget *parent = nullptr)
        : QComboBox(parent)
    {
        view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    }

    void showPopup() override
    {
        QComboBox::showPopup();
        QWidget *popup = view() ? view()->window() : nullptr;
        if (!popup)
            return;

        const QRect comboRect(mapToGlobal(QPoint(0, 0)), size());
        const QScreen *scr = screen() ? screen() : QGuiApplication::primaryScreen();
        const QRect avail = scr ? scr->availableGeometry() : comboRect;

        const int width = qMin(qMax(popup->width(), comboRect.width()),
                               avail.width() - 16);
        const int naturalH = popup->height();
        const int belowY = comboRect.bottom() + 1 + 7;
        const int availBelow = avail.bottom() - belowY - 8;
        int h = naturalH;
        int finalY = belowY;
        if (availBelow >= 120) {
            h = qMin(naturalH, availBelow);
        } else {
            // Combo is at the very bottom of the screen: keep the popup
            // below it but shrink (the list scrolls) and shift up just
            // enough to stay on screen.
            h = qMin(naturalH, qMax(80, avail.height() - 16));
            finalY = qBound(avail.top() + 8, belowY, avail.bottom() - h - 8);
        }
        const int finalX = qBound(avail.left() + 8, comboRect.left(),
                                  avail.right() - width - 8);

        popup->resize(width, h);
        const QPoint finalPos(finalX, finalY);
        const QPoint startPos(finalX, finalY - 12);
        popup->move(startPos);

        ensureAnimations(popup);
        m_effect->setEnabled(true);
        m_effect->setOpacity(0.0);
        m_fade->stop();
        m_fade->setStartValue(0.0);
        m_fade->setEndValue(1.0);
        m_slide->stop();
        m_slide->setStartValue(startPos);
        m_slide->setEndValue(finalPos);
        m_fade->start();
        m_slide->start();
    }

    void hidePopup() override
    {
        stopAnimations();
        QComboBox::hidePopup();
    }

private:
    void ensureAnimations(QWidget *popup)
    {
        if (m_fade)
            return;
        m_effect = new QGraphicsOpacityEffect(popup);
        m_effect->setOpacity(1.0);
        popup->setGraphicsEffect(m_effect);
        m_fade = new QPropertyAnimation(m_effect, "opacity", this);
        m_fade->setDuration(180);
        m_fade->setEasingCurve(Theme::easeOutQuint());
        m_slide = new QPropertyAnimation(popup, "pos", this);
        m_slide->setDuration(180);
        m_slide->setEasingCurve(Theme::easeOutQuint());
        // Once the fade lands, drop the effect: a permanently enabled
        // opacity effect forces offscreen rendering every frame.
        connect(m_fade, &QPropertyAnimation::finished, this, [this] {
            if (m_effect) {
                m_effect->setOpacity(1.0);
                m_effect->setEnabled(false);
            }
        });
    }

    void stopAnimations()
    {
        if (m_fade)
            m_fade->stop();
        if (m_slide)
            m_slide->stop();
        if (m_effect) {
            m_effect->setOpacity(1.0);
            m_effect->setEnabled(false);
        }
    }

    QGraphicsOpacityEffect *m_effect = nullptr;
    QPropertyAnimation *m_fade = nullptr;
    QPropertyAnimation *m_slide = nullptr;
};

// ---------------------------------------------------------------------------
// The graph itself: grid + live spectrum + EQ curve with draggable dots,
// and the preamp as the vertical slider column on the right.
// ---------------------------------------------------------------------------

class EqualizerPage::EqGraphView : public QWidget
{
public:
    explicit EqGraphView(QWidget *parent = nullptr)
        : QWidget(parent), m_bands(Player::kBandCount, 0.0)
    {
        setMinimumHeight(280);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::ArrowCursor);
    }

    // Wired up by EqualizerPage (plain callbacks: this class lives in the
    // .cpp, so it stays signal-free).
    std::function<void(int, double)> onBandChanged;
    std::function<void(double)> onPreampChanged;
    std::function<void()> onInteractionBegan;
    std::function<void(const QString &)> onHoverStatus;

    void setGains(const std::array<double, Player::kBandCount> &gains)
    {
        m_gains = gains;
        update();
    }

    void setPreamp(double preampDb)
    {
        m_preamp = std::clamp(preampDb, -kMaxGainDb, kMaxGainDb);
        update();
    }

    void setEnabled(bool enabled)
    {
        if (m_enabled == enabled)
            return;
        m_enabled = enabled;
        update();
    }

    void setAudioBands(const QVector<qreal> &bands)
    {
        if (bands.size() != Player::kBandCount)
            return;
        m_bands = bands;
        if (isVisible())
            update();
    }

    double preamp() const { return m_preamp; }
    const std::array<double, Player::kBandCount> &gains() const { return m_gains; }

protected:
    // -- geometry -----------------------------------------------------------
    QRectF plotRect() const
    {
        // Left strip: dB labels. Right strip: the preamp column.
        const qreal left = 48.0;
        const qreal right = width() - 78.0;
        const qreal top = 30.0;
        const qreal bottom = height() - 32.0;
        return QRectF(left, top, qMax(10.0, right - left), qMax(10.0, bottom - top));
    }

    qreal bandX(int i) const
    {
        const QRectF plot = plotRect();
        return plot.left() + plot.width() * (i + 0.5) / Player::kBandCount;
    }

    qreal gainY(double db) const
    {
        const QRectF plot = plotRect();
        return plot.top() + (kMaxGainDb - db) / (2.0 * kMaxGainDb) * plot.height();
    }

    double yGain(qreal y) const
    {
        const QRectF plot = plotRect();
        const double db = kMaxGainDb - (y - plot.top()) / plot.height() * 2.0 * kMaxGainDb;
        return std::clamp(db, -kMaxGainDb, kMaxGainDb);
    }

    qreal preampX() const { return width() - 39.0; }

    // Spectrum-coloured dots/labels, sweeping red -> teal -> magenta across
    // the bands like the reference equalizers.
    QColor bandColor(int i, bool faded) const
    {
        if (Theme::minimal())
            return faded ? Theme::muted() : Theme::text();
        const double t = Player::kBandCount > 1
                             ? double(i) / (Player::kBandCount - 1)
                             : 0.0;
        QColor color = QColor::fromHsvF(static_cast<float>(t) * 0.89f, 0.58f, 0.82f);
        if (faded)
            color = mixColor(color, QColor(150, 150, 158), 0.55);
        return color;
    }

    int bandAt(const QPointF &pos) const
    {
        const QRectF plot = plotRect();
        if (pos.y() < plot.top() - 16 || pos.y() > plot.bottom() + 12)
            return -1;
        const qreal slot = plot.width() / Player::kBandCount;
        int best = -1;
        qreal bestDist = slot * 0.6;
        for (int i = 0; i < Player::kBandCount; ++i) {
            const qreal d = std::abs(pos.x() - bandX(i));
            if (d < bestDist) {
                bestDist = d;
                best = i;
            }
        }
        return best;
    }

    bool onPreamp(const QPointF &pos) const
    {
        const QRectF plot = plotRect();
        return pos.x() > plot.right() + 10 && pos.y() >= plot.top() - 16
            && pos.y() <= plot.bottom() + 12;
    }

    static double snapDb(double db)
    {
        db = std::clamp(std::round(db * 10.0) / 10.0, -kMaxGainDb, kMaxGainDb);
        if (std::abs(db) < 0.25)
            db = 0.0;
        return db;
    }

    void ensureEnabled()
    {
        if (!m_enabled && onInteractionBegan)
            onInteractionBegan();
    }

    void applyBand(int index, const QPointF &pos)
    {
        const double db = snapDb(yGain(pos.y()));
        m_selected = index;
        if (std::abs(m_gains[index] - db) > 0.001) {
            m_gains[index] = db;
            if (onBandChanged)
                onBandChanged(index, db);
        }
        emitBandStatus(index);
        update();
    }

    void applyPreamp(const QPointF &pos)
    {
        const double db = snapDb(yGain(pos.y()));
        if (std::abs(m_preamp - db) > 0.001) {
            m_preamp = db;
            if (onPreampChanged)
                onPreampChanged(db);
        }
        emitPreampStatus();
        update();
    }

    void emitBandStatus(int index)
    {
        if (!onHoverStatus || index < 0)
            return;
        const int freq = Player::bandFrequencies()[index];
        onHoverStatus(tr("%1 · %2").arg(freqLongLabel(freq), formatDb(m_gains[index])));
    }

    void emitPreampStatus()
    {
        if (onHoverStatus)
            onHoverStatus(tr("Preamp · %1").arg(formatDb(m_preamp)));
    }

    void clearHoverStatus()
    {
        if (onHoverStatus)
            onHoverStatus(QString());
    }

    // -- painting -------------------------------------------------------------
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        const QRectF plot = plotRect();
        const bool enabled = m_enabled;
        const QColor accent = Theme::accent();

        // Plot background (inset panel inside the card).
        const QRectF bg = rect().adjusted(1, 1, -2, -2);
        QLinearGradient bgGrad(bg.topLeft(), bg.bottomLeft());
        bgGrad.setColorAt(0.0, QColor(255, 255, 255, 16));
        bgGrad.setColorAt(1.0, QColor(0, 0, 0, 52));
        const bool flat = Theme::minimal();
        if (!flat) {
            painter.setPen(hasFocus() ? QPen(accent, 1.5) : QPen(QColor(255, 255, 255, 30), 1.0));
            painter.setBrush(bgGrad);
            painter.drawRoundedRect(bg, 14.0, 14.0);
        }

        painter.save();
        QPainterPath clip;
        clip.addRect(plot);
        painter.setClipPath(clip);

        // Vertical gridlines (one per band).
        painter.setPen(QPen(QColor(255, 255, 255, 22), 1.0));
        for (int i = 0; !flat && i < Player::kBandCount; ++i) {
            const qreal x = bandX(i);
            painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        }

        // Horizontal gridlines with the 0 dB line emphasised.
        for (double db : {12.0, 6.0, 0.0, -6.0, -12.0}) {
            const qreal y = gainY(db);
            const bool zero = db == 0.0;
            painter.setPen(QPen(zero ? QColor(255, 255, 255, 72)
                                     : QColor(255, 255, 255, 26),
                                1.0));
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        }

        // Live spectrum: a smooth filled line through the band magnitudes.
        {
            QVector<QPointF> specPoints;
            specPoints.reserve(Player::kBandCount);
            bool anySignal = false;
            for (int i = 0; i < Player::kBandCount; ++i) {
                const double v = std::clamp(double(m_bands.at(i)), 0.0, 1.0);
                if (v > 0.02)
                    anySignal = true;
                specPoints.append(QPointF(bandX(i),
                                          plot.bottom() - v * plot.height() * 0.94));
            }
            if (anySignal) {
                const QPainterPath spec = smoothCurve(specPoints);
                QPainterPath fill = spec;
                fill.lineTo(specPoints.last().x(), plot.bottom());
                fill.lineTo(specPoints.first().x(), plot.bottom());
                fill.closeSubpath();
                QLinearGradient fillGrad(QPointF(0, plot.top()), QPointF(0, plot.bottom()));
                if (enabled) {
                    QColor top = accent;
                    top.setAlpha(52);
                    QColor bottom = accent;
                    bottom.setAlpha(6);
                    fillGrad.setColorAt(0.0, top);
                    fillGrad.setColorAt(1.0, bottom);
                    painter.setPen(QPen(QColor(accent.red(), accent.green(), accent.blue(), 135),
                                        1.5));
                } else {
                    fillGrad.setColorAt(0.0, QColor(255, 255, 255, 26));
                    fillGrad.setColorAt(1.0, QColor(255, 255, 255, 4));
                    painter.setPen(QPen(QColor(255, 255, 255, 70), 1.5));
                }
                painter.setBrush(fillGrad);
                painter.drawPath(fill);
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(spec);
            }
        }

        // The EQ curve through the band gains.
        QVector<QPointF> eqPoints;
        eqPoints.reserve(Player::kBandCount);
        for (int i = 0; i < Player::kBandCount; ++i)
            eqPoints.append(QPointF(bandX(i), gainY(m_gains[i])));
        const QPainterPath curve = smoothCurve(eqPoints);
        if (enabled) {
            if (!flat) {
                QColor glow = accent;
                glow.setAlpha(44);
                painter.setPen(QPen(glow, 6.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(curve);
            }
            painter.setPen(QPen(accent, 2.5));
        } else {
            painter.setPen(QPen(QColor(255, 255, 255, 105), 2.0));
        }
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(curve);

        painter.restore();

        // Band dots.
        for (int i = 0; i < Player::kBandCount; ++i) {
            const QPointF center(bandX(i), gainY(m_gains[i]));
            const bool active = i == m_dragBand || i == m_hover
                || (hasFocus() && i == m_selected);
            const qreal radius = (i == m_dragBand || i == m_hover) ? 8.5 : 6.5;

            if (hasFocus() && i == m_selected && i != m_dragBand) {
                painter.setPen(QPen(QColor(255, 255, 255, 110), 1.5));
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(center, radius + 4.0, radius + 4.0);
            }

            QColor fill = bandColor(i, !enabled);
            if (!enabled)
                fill.setAlpha(165);
            if (i == m_dragBand)
                fill = fill.lighter(118);
            painter.setPen(flat ? QPen(Qt::NoPen)
                                : QPen(active ? QColor(255, 255, 255, 235)
                                              : QColor(255, 255, 255, 195),
                                       active ? 2.0 : 1.5));
            painter.setBrush(fill);
            painter.drawEllipse(center, radius, radius);
        }

        // Left dB scale.
        painter.setFont(Theme::font(11));
        const QFontMetrics fm(Theme::font(11));
        for (double db : {12.0, 6.0, 0.0, -6.0, -12.0}) {
            const qreal y = gainY(db);
            const QString text = db == 0.0 ? QStringLiteral("0 dB")
                                           : QStringLiteral("%1 dB").arg(int(db));
            const int textW = fm.horizontalAdvance(text);
            QRectF textRect(plot.left() - 10 - textW, y - 9, textW, 18);
            if (db == 0.0 && !flat) {
                const QRectF box = textRect.adjusted(-6, -1, 6, 1);
                painter.setPen(QPen(QColor(255, 255, 255, 60), 1.0));
                painter.setBrush(QColor(255, 255, 255, 18));
                painter.drawRoundedRect(box, 4.0, 4.0);
            }
            painter.setPen(QColor(255, 255, 255, db == 0.0 ? 220 : 165));
            painter.setBrush(Qt::NoBrush);
            painter.drawText(textRect, Qt::AlignRight | Qt::AlignVCenter, text);
        }

        // Preamp separator + track + handle.
        const qreal sepX = plot.right() + 12.0;
        painter.setPen(QPen(QColor(255, 255, 255, 32), 1.0));
        painter.drawLine(QPointF(sepX, plot.top()), QPointF(sepX, plot.bottom()));

        const qreal px = preampX();
        const qreal trackTop = plot.top() + 6;
        const double handleDb = std::clamp(m_preamp, -kMaxGainDb, kMaxGainDb);
        const qreal handleY = plot.top()
            + (kMaxGainDb - handleDb) / (2.0 * kMaxGainDb) * plot.height();
        painter.setPen(QPen(QColor(255, 255, 255, 42), 3.0));
        painter.drawLine(QPointF(px, trackTop), QPointF(px, plot.bottom() - 4));
        if (enabled) {
            painter.setPen(QPen(accent, 3.0));
            painter.drawLine(QPointF(px, handleY), QPointF(px, plot.bottom() - 4));
        }
        const bool preampActive = m_dragPreamp || m_hoverPreamp;
        const qreal handleR = preampActive ? 9.5 : 8.0;
        painter.setPen(flat ? QPen(Qt::NoPen) : QPen(QColor(255, 255, 255, 220), 1.5));
        painter.setBrush(flat ? bandColor(0, !enabled) : enabled ? accent : QColor(150, 150, 158));
        painter.drawEllipse(QPointF(px, handleY), handleR, handleR);

        // Column title (top) and value (on the frequency-label row).
        painter.setFont(Theme::font(11, QFont::DemiBold));
        painter.setPen(QColor(255, 255, 255, 190));
        painter.setBrush(Qt::NoBrush);
        painter.drawText(QRectF(plot.right() + 2, 4, width() - plot.right() - 4, 18),
                         Qt::AlignHCenter | Qt::AlignVCenter, tr("Preamp"));
        painter.setPen(enabled ? accent.lighter(125) : QColor(255, 255, 255, 150));
        painter.drawText(QRectF(plot.right() + 2, plot.bottom() + 8,
                                width() - plot.right() - 4, 18),
                         Qt::AlignHCenter | Qt::AlignVCenter, formatDb(m_preamp));

        // Frequency labels under each band, coloured like its dot.
        painter.setFont(Theme::font(11, QFont::DemiBold));
        const int freqsHeight = 18;
        for (int i = 0; i < Player::kBandCount; ++i) {
            painter.setPen(bandColor(i, !enabled));
            if (!enabled)
                painter.setPen(QColor(200, 200, 208, 150));
            const qreal x = bandX(i);
            const qreal slot = plot.width() / Player::kBandCount;
            painter.drawText(QRectF(x - slot / 2, plot.bottom() + 8, slot, freqsHeight),
                             Qt::AlignHCenter | Qt::AlignVCenter,
                             freqLabel(Player::bandFrequencies()[i]));
        }

        // Value bubble over the hovered/dragged dot (or preamp handle).
        if (m_dragBand >= 0 || m_hover >= 0) {
            const int i = m_dragBand >= 0 ? m_dragBand : m_hover;
            drawBubble(painter, QPointF(bandX(i), gainY(m_gains[i])),
                       formatDb(m_gains[i]), plot);
        } else if (m_dragPreamp || m_hoverPreamp) {
            drawBubble(painter, QPointF(px, handleY), formatDb(m_preamp), plot);
        }
    }

    void drawBubble(QPainter &painter, const QPointF &anchor, const QString &text,
                    const QRectF &plot)
    {
        painter.setFont(Theme::font(11, QFont::DemiBold));
        const QFontMetrics fm(Theme::font(11, QFont::DemiBold));
        const int w = fm.horizontalAdvance(text) + 18;
        const int h = 22;
        int x = int(anchor.x()) - w / 2;
        x = qBound(int(plot.left()) + 2, x, int(plot.right()) - w - 2);
        int y = int(anchor.y()) - h - 12;
        if (y < int(plot.top()) + 2)
            y = int(anchor.y()) + 14;
        const QRectF bubble(x, y, w, h);
        if (Theme::minimal()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(Theme::menuSurface());
        } else {
            painter.setPen(QPen(QColor(255, 255, 255, 70), 1.0));
            painter.setBrush(QColor(10, 10, 14, 218));
        }
        painter.drawRoundedRect(bubble, Theme::corner(9), Theme::corner(9));
        painter.setPen(Qt::white);
        painter.setBrush(Qt::NoBrush);
        painter.drawText(bubble, Qt::AlignCenter, text);
    }

    // -- interaction ----------------------------------------------------------
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(event);
            return;
        }
        setFocus();
        const QPointF pos = event->position();
        if (onPreamp(pos)) {
            ensureEnabled();
            m_dragPreamp = true;
            m_hoverPreamp = true;
            applyPreamp(pos);
            event->accept();
        } else if (const int i = bandAt(pos); i >= 0) {
            ensureEnabled();
            m_dragBand = i;
            m_hover = i;
            applyBand(i, pos);
            event->accept();
        } else {
            QWidget::mousePressEvent(event);
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        const QPointF pos = event->position();
        if (m_dragBand >= 0) {
            applyBand(m_dragBand, pos);
            return;
        }
        if (m_dragPreamp) {
            applyPreamp(pos);
            return;
        }
        const int band = bandAt(pos);
        const bool preamp = band < 0 && onPreamp(pos);
        if (band != m_hover || preamp != m_hoverPreamp) {
            m_hover = band;
            m_hoverPreamp = preamp;
            if (band >= 0) {
                m_selected = band;
                emitBandStatus(band);
            } else if (preamp) {
                emitPreampStatus();
            } else {
                clearHoverStatus();
            }
            setCursor((band >= 0 || preamp) ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        m_dragBand = -1;
        m_dragPreamp = false;
        update();
        QWidget::mouseReleaseEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        const QPointF pos = event->position();
        if (onPreamp(pos)) {
            ensureEnabled();
            m_preamp = 0.0;
            if (onPreampChanged)
                onPreampChanged(0.0);
            emitPreampStatus();
            update();
            event->accept();
            return;
        }
        if (const int i = bandAt(pos); i >= 0) {
            ensureEnabled();
            m_selected = i;
            if (std::abs(m_gains[i]) > 0.001) {
                m_gains[i] = 0.0;
                if (onBandChanged)
                    onBandChanged(i, 0.0);
            }
            emitBandStatus(i);
            update();
            event->accept();
            return;
        }
        QWidget::mouseDoubleClickEvent(event);
    }

    void wheelEvent(QWheelEvent *event) override
    {
        const double step = event->angleDelta().y() > 0 ? 0.5 : -0.5;
        const QPointF pos = event->position();
        if (onPreamp(pos)) {
            ensureEnabled();
            m_preamp = snapDb(m_preamp + step);
            if (onPreampChanged)
                onPreampChanged(m_preamp);
            emitPreampStatus();
            update();
            event->accept();
            return;
        }
        if (const int i = bandAt(pos); i >= 0) {
            ensureEnabled();
            m_selected = i;
            m_gains[i] = snapDb(m_gains[i] + step);
            if (onBandChanged)
                onBandChanged(i, m_gains[i]);
            emitBandStatus(i);
            update();
            event->accept();
            return;
        }
        QWidget::wheelEvent(event);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        const int count = Player::kBandCount;
        auto adjustSelected = [this](double delta) {
            ensureEnabled();
            m_gains[m_selected] = snapDb(m_gains[m_selected] + delta);
            if (onBandChanged)
                onBandChanged(m_selected, m_gains[m_selected]);
            emitBandStatus(m_selected);
            update();
        };
        switch (event->key()) {
        case Qt::Key_Left:
            m_selected = (m_selected + count - 1) % count;
            emitBandStatus(m_selected);
            update();
            event->accept();
            return;
        case Qt::Key_Right:
            m_selected = (m_selected + 1) % count;
            emitBandStatus(m_selected);
            update();
            event->accept();
            return;
        case Qt::Key_Up:
            adjustSelected(0.5);
            event->accept();
            return;
        case Qt::Key_Down:
            adjustSelected(-0.5);
            event->accept();
            return;
        case Qt::Key_Home:
        case Qt::Key_0:
            ensureEnabled();
            m_gains[m_selected] = 0.0;
            if (onBandChanged)
                onBandChanged(m_selected, 0.0);
            emitBandStatus(m_selected);
            update();
            event->accept();
            return;
        default:
            break;
        }
        QWidget::keyPressEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hover = -1;
        m_hoverPreamp = false;
        setCursor(Qt::ArrowCursor);
        clearHoverStatus();
        update();
        QWidget::leaveEvent(event);
    }

private:
    std::array<double, Player::kBandCount> m_gains{};
    double m_preamp = 0.0;
    bool m_enabled = false;
    QVector<qreal> m_bands;
    int m_hover = -1;
    bool m_hoverPreamp = false;
    int m_dragBand = -1;
    bool m_dragPreamp = false;
    int m_selected = 0;
};

// ---------------------------------------------------------------------------
// The page: title/address-bar style header above a dark glass card holding
// the power/preset controls and the graph (same shape as the reference
// equalizer popovers, skinned with the Moodify theme).
// ---------------------------------------------------------------------------

void EqualizerPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_context.backend.player()->setSpectrumVisible(true);
}

void EqualizerPage::hideEvent(QHideEvent *event)
{
    m_context.backend.player()->setSpectrumVisible(false);
    QWidget::hideEvent(event);
}

bool EqualizerPage::event(QEvent *event)
{
    // Accent/dark-mode changes reapply the stylesheet; repaint the graph
    // and recolour the power icon with the new theme colors.
    if (event->type() == QEvent::StyleChange) {
        refreshPowerIcon();
        if (m_graph)
            m_graph->update();
    }
    return QWidget::event(event);
}

EqualizerPage::EqualizerPage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(14);

    auto *title = new QLabel(tr("Equalizer"), this);
    title->setFont(Theme::font(28, QFont::Black));
    root->addWidget(title);

    auto *subtitle = new QLabel(
        tr("10-band equalizer. Drag the dots to shape your sound"), this);
    subtitle->setFont(Theme::font(13));
    subtitle->setObjectName(QStringLiteral("SmallMuted"));
    root->addWidget(subtitle);

    // Dark glass card (EqCard QSS in Theme): the reference equalizer's
    // near-black panel, as a Moodify surface.
    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("EqCard"));
    card->setAttribute(Qt::WA_StyledBackground);
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(18, 16, 18, 14);
    cardLayout->setSpacing(12);

    auto *header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(10);

    m_powerBtn = new QToolButton(card);
    m_powerBtn->setObjectName(QStringLiteral("IconButton"));
    m_powerBtn->setCheckable(true);
    m_powerBtn->setFixedSize(36, 36);
    m_powerBtn->setCursor(Qt::PointingHandCursor);
    m_powerBtn->setIconSize(QSize(19, 19));
    header->addWidget(m_powerBtn);

    m_presetCombo = new EqPresetCombo(card);
    m_presetCombo->addItems(presetNames());
    m_presetCombo->setMinimumWidth(120);
    m_presetCombo->setCursor(Qt::PointingHandCursor);
    header->addWidget(m_presetCombo, 1);

    auto *bandsChip = new QLabel(tr("10 Bands"), card);
    bandsChip->setObjectName(QStringLiteral("EqBandsChip"));
    bandsChip->setAlignment(Qt::AlignCenter);
    bandsChip->setToolTip(tr("Moodify's DSP runs a fixed 10-band EQ"));
    header->addWidget(bandsChip);

    m_resetBtn = new QPushButton(tr("Reset"), card);
    m_resetBtn->setObjectName(QStringLiteral("OutlinePill"));
    m_resetBtn->setCursor(Qt::PointingHandCursor);
    m_resetBtn->setToolTip(tr("Reset all bands to flat"));
    header->addWidget(m_resetBtn);

    cardLayout->addLayout(header);

    m_graph = new EqGraphView(card);
    cardLayout->addWidget(m_graph, 1);

    auto *footer = new QHBoxLayout;
    footer->setContentsMargins(0, 0, 0, 0);
    footer->setSpacing(12);
    auto *hint = new QLabel(
        tr("Drag a dot to shape the sound · double-click a band to reset it · "
           "scroll to fine-tune · changes apply instantly"),
        card);
    hint->setObjectName(QStringLiteral("SmallMuted"));
    footer->addWidget(hint, 1);
    m_statusLabel = new QLabel(card);
    m_statusLabel->setFont(Theme::font(12, QFont::DemiBold));
    m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    footer->addWidget(m_statusLabel);
    cardLayout->addLayout(footer);

    root->addWidget(card, 1);

    refreshPowerIcon();
    m_statusLabel->setText(defaultStatusText());

    connect(m_powerBtn, &QToolButton::toggled, this, [this](bool on) {
        refreshPowerIcon();
        m_graph->setEnabled(on);
        if (m_statusLabel)
            m_statusLabel->setText(defaultStatusText());
        if (!m_updating)
            emitState();
    });
    connect(m_presetCombo, &QComboBox::currentTextChanged, this,
            &EqualizerPage::applyPreset);
    connect(m_resetBtn, &QPushButton::clicked, this, [this] {
        m_presetCombo->setCurrentText(QStringLiteral("Flat"));
        applyPreset(QStringLiteral("Flat"));
    });

    m_graph->onInteractionBegan = [this] {
        if (m_powerBtn->isChecked())
            return;
        const QSignalBlocker blocker(m_powerBtn);
        m_powerBtn->setChecked(true);
        refreshPowerIcon();
        m_graph->setEnabled(true);
    };
    m_graph->onBandChanged = [this](int, double) {
        if (!m_updating) {
            m_updating = true;
            m_presetCombo->setCurrentText(QStringLiteral("Custom"));
            m_updating = false;
        }
        emitState();
    };
    m_graph->onPreampChanged = [this](double) { emitState(); };
    m_graph->onHoverStatus = [this](const QString &text) {
        if (m_statusLabel)
            m_statusLabel->setText(text.isEmpty() ? defaultStatusText() : text);
    };
}

QStringList EqualizerPage::presetNames()
{
    return {
        QStringLiteral("Flat"),      QStringLiteral("Bass Boost"), QStringLiteral("Pop"),
        QStringLiteral("Rock"),      QStringLiteral("Electronic"), QStringLiteral("Vocal"),
        QStringLiteral("Jazz"),      QStringLiteral("Late Night"), QStringLiteral("Powerful"), QStringLiteral("Custom"),
    };
}

std::array<double, Player::kBandCount> EqualizerPage::presetGains(const QString &name)
{
    if (name == QStringLiteral("Bass Boost"))
        return {6.5, 5.5, 4.0, 2.0, 0.5, 0.0, 0.0, 0.5, 1.0, 1.5};
    if (name == QStringLiteral("Pop"))
        return {-1.0, 1.5, 3.5, 4.0, 2.0, -1.0, -1.5, 1.0, 2.5, 3.0};
    if (name == QStringLiteral("Rock"))
        return {4.5, 3.0, 1.5, -1.0, -2.0, 0.5, 2.5, 4.0, 4.5, 4.0};
    if (name == QStringLiteral("Electronic"))
        return {5.5, 4.5, 2.0, 0.0, -2.0, 1.0, 2.5, 4.0, 5.0, 4.5};
    if (name == QStringLiteral("Vocal"))
        return {-3.0, -2.0, -1.0, 1.5, 4.0, 5.0, 4.0, 2.0, 0.5, -1.0};
    if (name == QStringLiteral("Jazz"))
        return {3.0, 2.0, 1.0, 2.0, -1.5, -1.5, 0.5, 2.0, 3.0, 3.5};
    if (name == QStringLiteral("Late Night"))
        return {-2.0, -1.0, 1.5, 2.5, 2.0, 1.5, 0.5, -1.5, -3.0, -4.0};
    if (name == QStringLiteral("Powerful"))
        return {5.0, 4.0, 3.0, 2.0, 1.0, 1.0, 2.0, 3.5, 4.5, 5.5};
    return {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
}

void EqualizerPage::setState(bool enabled, double preampDb,
                             const std::array<double, Player::kBandCount> &gains)
{
    m_updating = true;
    {
        const QSignalBlocker blocker(m_powerBtn);
        m_powerBtn->setChecked(enabled);
    }
    refreshPowerIcon();
    m_graph->setEnabled(enabled);
    m_graph->setGains(gains);
    m_graph->setPreamp(preampDb);

    QString matched = QStringLiteral("Custom");
    for (const QString &preset : presetNames()) {
        if (preset == QStringLiteral("Custom"))
            continue;
        const auto pg = presetGains(preset);
        bool same = true;
        for (int i = 0; i < Player::kBandCount; ++i) {
            if (std::abs(pg[i] - gains[i]) > 0.15) {
                same = false;
                break;
            }
        }
        if (same) {
            matched = preset;
            break;
        }
    }
    m_presetCombo->setCurrentText(matched);
    if (m_statusLabel)
        m_statusLabel->setText(defaultStatusText());
    m_updating = false;
}

void EqualizerPage::applyPreset(const QString &name)
{
    if (m_updating || name == QStringLiteral("Custom"))
        return;

    const auto gains = presetGains(name);
    m_graph->setGains(gains);
    if (name != QStringLiteral("Flat") && !m_powerBtn->isChecked()) {
        const QSignalBlocker blocker(m_powerBtn);
        m_powerBtn->setChecked(true);
        refreshPowerIcon();
        m_graph->setEnabled(true);
    }
    if (m_statusLabel)
        m_statusLabel->setText(defaultStatusText());
    emitState();
}

void EqualizerPage::refreshPowerIcon()
{
    if (!m_powerBtn)
        return;
    const bool on = m_powerBtn->isChecked();
    m_powerBtn->setIcon(Theme::icon(
        QStringLiteral("power"), on ? Theme::accent() : QColor(255, 255, 255, 175), 19));
    m_powerBtn->setToolTip(on ? tr("Disable Equalizer") : tr("Enable Equalizer"));
    m_powerBtn->setChecked(on);
}

QString EqualizerPage::defaultStatusText() const
{
    if (!m_powerBtn || !m_powerBtn->isChecked())
        return tr("Equalizer off");
    const QString preset = m_presetCombo ? m_presetCombo->currentText() : QString();
    if (preset == QStringLiteral("Custom"))
        return tr("Custom curve");
    return preset.isEmpty() ? QString() : tr("%1 preset").arg(preset);
}

void EqualizerPage::emitState()
{
    emit equalizerChanged(m_powerBtn->isChecked(), m_graph->preamp(), m_graph->gains());
}

void EqualizerPage::setAudioBands(const QVector<qreal> &bands)
{
    if (m_graph)
        m_graph->setAudioBands(bands);
}
