#include "ModalDialog.h"

#include "Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QShowEvent>
#include <QTextEdit>
#include <QVBoxLayout>

namespace moodify {
namespace {

constexpr int kCardWidth = 400;

QFrame *makeCard(QWidget *parent)
{
    auto *card = new QFrame(parent);
    card->setObjectName(QStringLiteral("ModalCard"));
    card->setAttribute(Qt::WA_StyledBackground);
    card->setFixedWidth(kCardWidth);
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
                         const QString &confirmText, QWidget *parent, bool password,
                         bool multiLine)
    : QDialog(parent ? parent->window() : nullptr)
{
    setWindowTitle(title);
    setModal(true);
    setWindowFlag(Qt::FramelessWindowHint);
    setWindowFlag(Qt::WindowStaysOnTopHint, false);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 24, 24, 24);

    QFrame *card = makeCard(this);
    m_card = card;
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
        if (multiLine) {
            m_multiEdit = new QTextEdit(card);
            m_multiEdit->setFixedHeight(110);
            m_multiEdit->setAcceptRichText(false);
            layout->addWidget(m_multiEdit);
        } else {
            m_edit = new QLineEdit(card);
            m_edit->setFixedHeight(38);
            if (password)
                m_edit->setEchoMode(QLineEdit::Password);
            layout->addWidget(m_edit);
            connect(m_edit, &QLineEdit::returnPressed, this, &QDialog::accept);
        }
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

    root->addWidget(card, 0, Qt::AlignCenter);

    // An opaque window showing a dimmed snapshot of the host behind the
    // card. A per-pixel translucent window let parts of the app show
    // through the card after partial repaints. The window covers the host
    // in screen coordinates (move() takes screen coordinates, not the
    // parent-widget coordinates rect().center() is in), so the card is
    // centered on the host window wherever that sits on screen.
    if (QWidget *host = parentWidget()) {
        m_backdrop = host->grab();
        setGeometry(QRect(host->mapToGlobal(QPoint(0, 0)), host->size()));
    } else {
        adjustSize();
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
    } else if (m_multiEdit) {
        m_multiEdit->setFocus();
        m_multiEdit->selectAll();
    }
}

void ModalDialog::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (m_backdrop.isNull()) {
        painter.fillRect(rect(), QColor(28, 28, 38));
        return;
    }
    painter.drawPixmap(rect(), m_backdrop);
    painter.fillRect(rect(), QColor(0, 0, 0, 150));
}

void ModalDialog::mousePressEvent(QMouseEvent *event)
{
    if (m_card && !m_card->geometry().contains(event->position().toPoint())) {
        reject();
        return;
    }
    QDialog::mousePressEvent(event);
}

QString ModalDialog::text() const
{
    if (m_multiEdit)
        return m_multiEdit->toPlainText();
    return m_edit ? m_edit->text() : QString();
}

void ModalDialog::setText(const QString &text)
{
    if (m_multiEdit)
        m_multiEdit->setPlainText(text);
    else if (m_edit)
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

QString ModalDialog::getMultiLineText(QWidget *parent, const QString &title, const QString &label,
                                      const QString &initial, const QString &confirmText,
                                      bool *ok)
{
    ModalDialog dialog(title, label, Mode::Text, confirmText, parent, false, true);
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
