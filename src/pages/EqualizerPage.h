#pragma once

#include <QWidget>
#include <QVector>

#include <array>

#include "Player.h"

class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;
namespace moodify {
struct AppContext;
}

// In-window equalizer page: a normal page in the main content stack
// (like Settings/Lyrics), not a separate dialog window. The graph is in
// the style of the classic macOS menu-bar equalizers — a smooth curve
// through draggable, spectrum-coloured band dots over the live spectrum,
// with the Moodify glass theme around it.
class EqualizerPage : public QWidget
{
    Q_OBJECT
public:
    explicit EqualizerPage(moodify::AppContext &context, QWidget *parent = nullptr);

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
    bool event(QEvent *event) override;

private:
    class EqGraphView;

    void emitState();
    void applyPreset(const QString &name);
    void refreshPowerIcon();
    QString defaultStatusText() const;

    moodify::AppContext &m_context;
    EqGraphView *m_graph = nullptr;
    QToolButton *m_powerBtn = nullptr;
    QComboBox *m_presetCombo = nullptr;
    QPushButton *m_resetBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
    bool m_updating = false;
};
