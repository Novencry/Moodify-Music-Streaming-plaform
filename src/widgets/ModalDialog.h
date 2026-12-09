#pragma once

#include <QDialog>
#include <QPixmap>
#include <QString>

class QFrame;
class QLabel;
class QLineEdit;
class QPropertyAnimation;
class QPushButton;
class QTextEdit;

namespace moodify {

// Modal sheet: an opaque centered card over a dimmed snapshot of the host
// window, fade-in animation, ghost Cancel + accent primary buttons.
// Clicking the dimmed area cancels. Replaces QInputDialog/QMessageBox for
// in-app prompts.
class ModalDialog : public QDialog
{
    Q_OBJECT
public:
    enum class Mode { Text, Info, Confirm };

    ModalDialog(const QString &title, const QString &message, Mode mode,
                const QString &confirmText = QStringLiteral("OK"),
                QWidget *parent = nullptr, bool password = false, bool multiLine = false);

    QString text() const;
    void setText(const QString &text);

    // Text prompt (e.g. naming a playlist). Returns entered text; *ok is
    // false when cancelled. password=true masks the input (secrets).
    static QString getText(QWidget *parent, const QString &title, const QString &label,
                           const QString &initial = {},
                           const QString &confirmText = QStringLiteral("OK"),
                           bool *ok = nullptr, bool password = false);

    // Multi-line variant of getText (bio/notes style prompts).
    static QString getMultiLineText(QWidget *parent, const QString &title, const QString &label,
                                    const QString &initial = {},
                                    const QString &confirmText = QStringLiteral("OK"),
                                    bool *ok = nullptr);

    // Single-button information alert.
    static void inform(QWidget *parent, const QString &title, const QString &message);

    // Two-button confirmation (ghost Cancel + accent confirm).
    // Returns true only when the confirm button was pressed.
    static bool confirm(QWidget *parent, const QString &title, const QString &message,
                        const QString &confirmText = QStringLiteral("OK"));

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QPixmap m_backdrop;
    QFrame *m_card = nullptr;
    QLineEdit *m_edit = nullptr;
    QTextEdit *m_multiEdit = nullptr;
    QPropertyAnimation *m_fadeAnim = nullptr;
};

} // namespace moodify
