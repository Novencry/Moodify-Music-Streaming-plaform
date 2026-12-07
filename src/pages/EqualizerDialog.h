#pragma once

#include <QDialog>
#include <QVector>

#include <array>

#include "Player.h"


class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class ToggleSwitch;




class EqualizerDialog : public QDialog
{
    Q_OBJECT
public:
    explicit EqualizerDialog(QWidget *parent = nullptr);

    void setState(bool enabled, double preampDb,
                  const std::array<double, moodify::Player::kBandCount> &gains);
    void setAudioBands(const QVector<qreal> &bands);

    static QStringList presetNames();
    static std::array<double, moodify::Player::kBandCount> presetGains(const QString &name);

signals:
    void equalizerChanged(bool enabled, double preampDb,
                          const std::array<double, moodify::Player::kBandCount> &gains);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    class SpectrumView;

    void emitState();
    void applyPreset(const QString &name);
    void updateLabels();

    ToggleSwitch *m_enableToggle = nullptr;
    QComboBox *m_presetCombo = nullptr;
    QPushButton *m_resetBtn = nullptr;
    SpectrumView *m_spectrum = nullptr;
    QSlider *m_preampSlider = nullptr;
    QLabel *m_preampLabel = nullptr;
    std::array<QSlider *, moodify::Player::kBandCount> m_bandSliders{};
    std::array<QLabel *, moodify::Player::kBandCount> m_bandValueLabels{};
    bool m_updating = false;
};
