#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QPropertyAnimation;
class QPushButton;

namespace moodify {

// Polished frosted-glass modal sheet (Apple/Spotify-style): centered card
// with soft shadow, fade-in animation, ghost Cancel + accent/destructive
// primary buttons. Replaces QInputDialog/QMessageBox for in-app prompts.
class ModalDialog : public QDialog
{
    Q_OBJECT
public:
    enum class Mode { Text, Confirm, Info };

    ModalDialog(const QString &title, const QString &message, Mode mode,
                const QString &confirmText = QStringLiteral("OK"),
                bool destructive = false, QWidget *parent = nullptr);

    QString text() const;
    void setText(const QString &text);

    // Text prompt (e.g. naming a playlist). Returns entered text; *ok is
    // false when cancelled.
    static QString getText(QWidget *parent, const QString &title, const QString &label,
                           const QString &initial = {},
                           const QString &confirmText = QStringLiteral("OK"),
                           bool *ok = nullptr);

    // Yes/no confirmation. destructive=true styles the confirm button red.
    static bool confirm(QWidget *parent, const QString &title, const QString &message,
                        const QString &confirmText = QStringLiteral("OK"),
                        bool destructive = false);

    // Single-button information alert.
    static void inform(QWidget *parent, const QString &title, const QString &message);

protected:
    void showEvent(QShowEvent *event) override;

private:
    QLineEdit *m_edit = nullptr;
    QPropertyAnimation *m_fadeAnim = nullptr;
};

} // namespace moodify
