#include "EqualizerDialog.h"

#include "Backend.h"
#include "Theme.h"
#include "ToggleSwitch.h"

#include <QHideEvent>
#include <QShowEvent>

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>

using namespace moodify;

class EqualizerDialog::SpectrumView : public QWidget
{
public:
    explicit SpectrumView(QWidget *parent = nullptr)
        : QWidget(parent), m_bands(Player::kBandCount, 0.0)
    {
        setFixedHeight(72);
    }

    void setBands(const QVector<qreal> &bands)
    {
        if (bands.size() == Player::kBandCount)
            m_bands = bands;
        if (isVisible())
            update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        QLinearGradient bgGrad(rect().topLeft(), rect().bottomLeft());
        bgGrad.setColorAt(0.0, QColor(255, 255, 255, 22));
        bgGrad.setColorAt(1.0, QColor(255, 255, 255, 8));
        painter.setPen(QPen(QColor(255, 255, 255, 28), 1.0));
        painter.setBrush(bgGrad);
        painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 10.0, 10.0);

        const int count = Player::kBandCount;
        const qreal padX = 14.0;
        const qreal padY = 8.0;
        const qreal availW = width() - padX * 2.0;
        const qreal slotW = availW / count;
        const qreal barW = qMin(24.0, slotW * 0.56);
        const qreal maxH = height() - padY * 2.0;

        painter.setPen(Qt::NoPen);
        for (int i = 0; i < count; ++i) {
            const qreal v = std::clamp(m_bands.at(i), 0.04, 1.0);
            const qreal h = qMax(4.0, maxH * v);
            const qreal x = padX + i * slotW + (slotW - barW) * 0.5;
            const qreal y = height() - padY - h;

            QLinearGradient gradient(x, y, x, height() - padY);
            gradient.setColorAt(0.0, Theme::green().lighter(112));
            gradient.setColorAt(1.0, Theme::green().darker(125));
            painter.setBrush(gradient);
            painter.drawRoundedRect(QRectF(x, y, barW, h), 3.0, 3.0);
        }
    }

private:
    QVector<qreal> m_bands;
};

void EqualizerDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    Backend::instance()->player()->setSpectrumVisible(true);
}

void EqualizerDialog::hideEvent(QHideEvent *event)
{
    Backend::instance()->player()->setSpectrumVisible(false);
    QDialog::hideEvent(event);
}

EqualizerDialog::EqualizerDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("10-Band Equalizer"));
    setMinimumSize(700, 440);
    setStyleSheet(QStringLiteral(
        "QSlider::groove:vertical { width: 4px; background: rgba(255,255,255,55); border-radius: 2px; }"
        "QSlider::handle:vertical { background: #FFFFFF; border: 1px solid rgba(0,0,0,80); "
        "width: 14px; height: 14px; margin: 0 -5px; border-radius: 7px; }"
        "QSlider::handle:vertical:hover { background: %1; border: 1px solid %1; }")
                      .arg(Theme::green().name()));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    root->setSpacing(14);

    auto *header = new QHBoxLayout;
    header->setSpacing(10);

    auto *enableLabel = new QLabel(tr("Enable Equalizer"), this);
    enableLabel->setFont(Theme::font(13, QFont::DemiBold));
    m_enableToggle = new ToggleSwitch(this);
    m_presetCombo = new QComboBox(this);
    m_presetCombo->addItems(presetNames());
    m_presetCombo->setMinimumWidth(150);
    m_resetBtn = new QPushButton(tr("Reset Flat"), this);
    m_resetBtn->setObjectName(QStringLiteral("OutlinePill"));
    m_resetBtn->setCursor(Qt::PointingHandCursor);

    header->addWidget(m_enableToggle);
    header->addWidget(enableLabel);
    header->addStretch(1);
    header->addWidget(new QLabel(tr("Preset:"), this));
    header->addWidget(m_presetCombo);
    header->addWidget(m_resetBtn);
    root->addLayout(header);

    m_spectrum = new SpectrumView(this);
    root->addWidget(m_spectrum);

    auto *slidersFrame = new QFrame(this);
    slidersFrame->setObjectName(QStringLiteral("Card"));
    auto *slidersRow = new QHBoxLayout(slidersFrame);
    slidersRow->setContentsMargins(14, 14, 14, 12);
    slidersRow->setSpacing(10);

    auto makeBandColumn = [&](const QString &freqLabel, QSlider *&sliderOut, QLabel *&valOut) {
        auto *col = new QVBoxLayout;
        col->setSpacing(6);

        valOut = new QLabel(QStringLiteral("0.0"), slidersFrame);
        valOut->setObjectName(QStringLiteral("SmallMuted"));
        valOut->setAlignment(Qt::AlignCenter);

        sliderOut = new QSlider(Qt::Vertical, slidersFrame);
        sliderOut->setRange(-120, 120);
        sliderOut->setValue(0);
        sliderOut->setMinimumHeight(150);
        sliderOut->setCursor(Qt::PointingHandCursor);

        auto *freq = new QLabel(freqLabel, slidersFrame);
        freq->setObjectName(QStringLiteral("SmallMuted"));
        freq->setAlignment(Qt::AlignCenter);

        col->addWidget(valOut);
        col->addWidget(sliderOut, 1, Qt::AlignHCenter);
        col->addWidget(freq);
        slidersRow->addLayout(col, 1);
    };

    makeBandColumn(tr("Pre"), m_preampSlider, m_preampLabel);

    auto *sep = new QFrame(slidersFrame);
    sep->setFixedWidth(1);
    sep->setStyleSheet(QStringLiteral("background: rgba(0,0,0,22);"));
    slidersRow->addWidget(sep);

    const auto &freqs = Player::bandFrequencies();
    for (int i = 0; i < Player::kBandCount; ++i) {
        const QString lbl = freqs[i] >= 1000
                                ? QStringLiteral("%1k").arg(freqs[i] / 1000)
                                : QString::number(freqs[i]);
        makeBandColumn(lbl, m_bandSliders[i], m_bandValueLabels[i]);
    }
    root->addWidget(slidersFrame, 1);

    auto *hint = new QLabel(
        tr("Changes apply instantly, powered by the real-time 10-band BiQuad DSP "
           "(ffmpeg decode → EQ → audio output)."),
        this);
    hint->setObjectName(QStringLiteral("SmallMuted"));
    root->addWidget(hint);

    connect(m_enableToggle, &ToggleSwitch::toggled, this, [this](bool) { emitState(); });
    connect(m_presetCombo, &QComboBox::currentTextChanged, this, &EqualizerDialog::applyPreset);
    connect(m_resetBtn, &QPushButton::clicked, this, [this] {
        m_presetCombo->setCurrentText(QStringLiteral("Flat"));
        applyPreset(QStringLiteral("Flat"));
    });
    connect(m_preampSlider, &QSlider::valueChanged, this, [this] {
        updateLabels();
        if (!m_updating)
            emitState();
    });
    for (int i = 0; i < Player::kBandCount; ++i) {
        connect(m_bandSliders[i], &QSlider::valueChanged, this, [this] {
            if (!m_updating) {
                m_updating = true;
                m_presetCombo->setCurrentText(QStringLiteral("Custom"));
                m_updating = false;
                updateLabels();
                emitState();
            }
        });
    }
}

QStringList EqualizerDialog::presetNames()
{
    return {
        QStringLiteral("Flat"),      QStringLiteral("Bass Boost"), QStringLiteral("Pop"),
        QStringLiteral("Rock"),      QStringLiteral("Electronic"), QStringLiteral("Vocal"),
        QStringLiteral("Jazz"),      QStringLiteral("Late Night"), QStringLiteral("Powerful"), QStringLiteral("Custom"),
    };
}

std::array<double, Player::kBandCount> EqualizerDialog::presetGains(const QString &name)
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

void EqualizerDialog::setState(bool enabled, double preampDb,
                               const std::array<double, Player::kBandCount> &gains)
{
    m_updating = true;
    m_enableToggle->setChecked(enabled);
    m_preampSlider->setValue(qRound(preampDb * 10.0));
    for (int i = 0; i < Player::kBandCount; ++i)
        m_bandSliders[i]->setValue(qRound(gains[i] * 10.0));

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
    updateLabels();
    m_updating = false;
}

void EqualizerDialog::applyPreset(const QString &name)
{
    if (m_updating || name == QStringLiteral("Custom"))
        return;

    m_updating = true;
    const auto gains = presetGains(name);
    for (int i = 0; i < Player::kBandCount; ++i)
        m_bandSliders[i]->setValue(qRound(gains[i] * 10.0));
    if (name != QStringLiteral("Flat") && !m_enableToggle->isChecked())
        m_enableToggle->setChecked(true);
    updateLabels();
    m_updating = false;
    emitState();
}

void EqualizerDialog::updateLabels()
{
    const double pre = m_preampSlider->value() / 10.0;
    m_preampLabel->setText(QString::asprintf("%+.1f", pre));
    for (int i = 0; i < Player::kBandCount; ++i) {
        const double v = m_bandSliders[i]->value() / 10.0;
        m_bandValueLabels[i]->setText(QString::asprintf("%+.1f", v));
    }
}

void EqualizerDialog::emitState()
{
    std::array<double, Player::kBandCount> gains{};
    for (int i = 0; i < Player::kBandCount; ++i)
        gains[i] = m_bandSliders[i]->value() / 10.0;
    emit equalizerChanged(m_enableToggle->isChecked(), m_preampSlider->value() / 10.0, gains);
}

void EqualizerDialog::setAudioBands(const QVector<qreal> &bands)
{
    if (m_spectrum)
        m_spectrum->setBands(bands);
}
