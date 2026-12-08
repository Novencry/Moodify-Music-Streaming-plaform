#include "ModalDialog.h"

#include "Theme.h"

#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>

namespace moodify {
namespace {

QFrame *makeCard(QWidget *parent)
{
    auto *card = new QFrame(parent);
    card->setObjectName(QStringLiteral("ModalCard"));
    auto *shadow = new QGraphicsDropShadowEffect(card);
    shadow->setBlurRadius(28);
    shadow->setOffset(0, 10);
    shadow->setColor(QColor(0, 0, 0, 150));
    card->setGraphicsEffect(shadow);
    return card;
}

QPushButton *makeButton(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(objectName);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedHeight(36);
    button->setMinimumWidth(96);
    return button;
}

} // namespace

ModalDialog::ModalDialog(const QString &title, const QString &message, Mode mode,
                         const QString &confirmText, QWidget *parent, bool password)
    : QDialog(parent)
{
    setWindowTitle(title);
    setModal(true);
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowFlag(Qt::FramelessWindowHint);
    setWindowFlag(Qt::WindowStaysOnTopHint, false);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(28, 28, 28, 28);

    QFrame *card = makeCard(this);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(22, 20, 22, 20);
    layout->setSpacing(12);

    auto *titleLabel = new QLabel(title, card);
    titleLabel->setFont(Theme::font(17, QFont::DemiBold));
    layout->addWidget(titleLabel);

    if (!message.isEmpty()) {
        auto *messageLabel = new QLabel(message, card);
        messageLabel->setWordWrap(true);
        messageLabel->setObjectName(QStringLiteral("MutedLabel"));
        layout->addWidget(messageLabel);
    }

    if (mode == Mode::Text) {
        m_edit = new QLineEdit(card);
        m_edit->setFixedHeight(38);
        if (password)
            m_edit->setEchoMode(QLineEdit::Password);
        layout->addWidget(m_edit);
        connect(m_edit, &QLineEdit::returnPressed, this, &QDialog::accept);
    }

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    if (mode != Mode::Info) {
        QPushButton *cancel = makeButton(tr("Cancel"),
                                         QStringLiteral("ModalCancel"), card);
        buttons->addWidget(cancel);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    }
    // "OK" arrives as the untranslated default from several call
    // sites; translate that sentinel here, pass real labels through.
    const QString confirmLabel =
        confirmText == QStringLiteral("OK") ? tr("OK") : confirmText;
    QPushButton *confirm = makeButton(confirmLabel, QStringLiteral("ModalPrimary"), card);
    confirm->setDefault(true);
    buttons->addWidget(confirm);
    connect(confirm, &QPushButton::clicked, this, &QDialog::accept);
    layout->addLayout(buttons);

    root->addWidget(card);

    setFixedSize(420, sizeHint().height() + 56);
    if (parentWidget()) {
        // Center on the parent *window's screen geometry*. (The old
        // parentWidget()->rect().center() is in parent-widget
        // coordinates, but move() takes screen coordinates — dialogs
        // landed offset toward the top-left whenever the parent
        // widget wasn't at the screen origin, e.g. Settings pages.)
        const QRect windowRect = parentWidget()->window()->frameGeometry();
        move(windowRect.center() - rect().center());
    }

    // Fade-in via window opacity (compositor/GPU friendly, living in the
    // window manager rather than repainting the card every frame).
    m_fadeAnim = new QPropertyAnimation(this, "windowOpacity", this);
    m_fadeAnim->setDuration(210);
    m_fadeAnim->setStartValue(0.0);
    m_fadeAnim->setEndValue(1.0);
    m_fadeAnim->setEasingCurve(Theme::easeOutQuint());
}

void ModalDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    setWindowOpacity(0.0);
    if (m_fadeAnim)
        m_fadeAnim->start();
    if (m_edit) {
        m_edit->setFocus();
        m_edit->selectAll();
    }
}

QString ModalDialog::text() const
{
    return m_edit ? m_edit->text() : QString();
}

void ModalDialog::setText(const QString &text)
{
    if (m_edit)
        m_edit->setText(text);
}

QString ModalDialog::getText(QWidget *parent, const QString &title, const QString &label,
                             const QString &initial, const QString &confirmText, bool *ok,
                             bool password)
{
    ModalDialog dialog(title, label, Mode::Text, confirmText, parent, password);
    dialog.setText(initial);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    if (ok)
        *ok = accepted;
    return dialog.text();
}

void ModalDialog::inform(QWidget *parent, const QString &title, const QString &message)
{
    ModalDialog dialog(title, message, Mode::Info, QStringLiteral("OK"), parent);
    dialog.exec();
}

bool ModalDialog::confirm(QWidget *parent, const QString &title, const QString &message,
                          const QString &confirmText)
{
    ModalDialog dialog(title, message, Mode::Confirm, confirmText, parent);
    return dialog.exec() == QDialog::Accepted;
}

} // namespace moodify
