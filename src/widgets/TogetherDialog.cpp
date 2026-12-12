#include "TogetherDialog.h"

#include "TogetherSession.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

namespace moodify {

TogetherDialog::TogetherDialog(TogetherSession *session, QWidget *parent)
    : QDialog(parent)
    , m_session(session)
{
    setWindowTitle(tr("Together"));
    setModal(false);
    resize(460, 560);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(10);

    auto *title = new QLabel(tr("Listen together"), this);
    title->setStyleSheet(QStringLiteral("font-weight: 700; font-size: 17px;"));
    layout->addWidget(title);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    m_codeLabel = new QLabel(this);
    m_codeLabel->setStyleSheet(QStringLiteral("font-weight: 700;"));
    layout->addWidget(m_codeLabel);

    auto *form = new QFormLayout;
    m_serverEdit = new QLineEdit(this);
    m_serverEdit->setText(m_session->serverBaseUrl());
    m_serverEdit->setPlaceholderText(QStringLiteral("https://…workers.dev"));
    form->addRow(tr("Server"), m_serverEdit);
    m_nameEdit = new QLineEdit(this);
    m_nameEdit->setText(m_session->displayName());
    form->addRow(tr("Display name"), m_nameEdit);
    layout->addLayout(form);

    m_allowAddCheck = new QCheckBox(tr("Guests can add tracks"), this);
    m_allowAddCheck->setChecked(true);
    m_allowControlCheck = new QCheckBox(tr("Guests can control playback"), this);
    m_requireApprovalCheck = new QCheckBox(tr("Require host approval to join"), this);
    layout->addWidget(m_allowAddCheck);
    layout->addWidget(m_allowControlCheck);
    layout->addWidget(m_requireApprovalCheck);

    auto *hostJoinRow = new QHBoxLayout;
    m_createButton = new QPushButton(tr("Create session"), this);
    m_codeEdit = new QLineEdit(this);
    m_codeEdit->setPlaceholderText(tr("Join code"));
    m_codeEdit->setMaximumWidth(110);
    m_joinButton = new QPushButton(tr("Join"), this);
    m_leaveButton = new QPushButton(tr("Leave / End"), this);
    hostJoinRow->addWidget(m_createButton);
    hostJoinRow->addStretch(1);
    hostJoinRow->addWidget(m_codeEdit);
    hostJoinRow->addWidget(m_joinButton);
    hostJoinRow->addWidget(m_leaveButton);
    layout->addLayout(hostJoinRow);

    auto *participantsTitle = new QLabel(tr("In this room"), this);
    participantsTitle->setStyleSheet(QStringLiteral("font-weight: 700;"));
    layout->addWidget(participantsTitle);
    m_participantsList = new QListWidget(this);
    layout->addWidget(m_participantsList, 1);

    auto *actionsRow = new QHBoxLayout;
    m_approveButton = new QPushButton(tr("Approve"), this);
    m_rejectButton = new QPushButton(tr("Reject"), this);
    m_kickButton = new QPushButton(tr("Kick"), this);
    m_banButton = new QPushButton(tr("Ban"), this);
    actionsRow->addWidget(m_approveButton);
    actionsRow->addWidget(m_rejectButton);
    actionsRow->addWidget(m_kickButton);
    actionsRow->addWidget(m_banButton);
    actionsRow->addStretch(1);
    layout->addLayout(actionsRow);

    auto *closeRow = new QHBoxLayout;
    closeRow->addStretch(1);
    auto *closeButton = new QPushButton(tr("Close"), this);
    closeRow->addWidget(closeButton);
    layout->addLayout(closeRow);

    connect(m_serverEdit, &QLineEdit::editingFinished, this, [this] {
        m_session->setServerBaseUrl(m_serverEdit->text());
    });
    connect(m_nameEdit, &QLineEdit::editingFinished, this, [this] {
        m_session->setDisplayName(m_nameEdit->text());
    });
    connect(m_createButton, &QPushButton::clicked, this, [this] {
        m_session->createSession(m_allowAddCheck->isChecked(), m_allowControlCheck->isChecked(),
                                 m_requireApprovalCheck->isChecked());
    });
    connect(m_joinButton, &QPushButton::clicked, this, [this] {
        const QString code = m_codeEdit->text().trimmed();
        if (!code.isEmpty())
            m_session->joinWithCode(code);
    });
    connect(m_leaveButton, &QPushButton::clicked, this, [this] { m_session->leave(); });
    connect(m_approveButton, &QPushButton::clicked, this, [this] {
        const QString id = selectedParticipantId();
        if (!id.isEmpty())
            m_session->approveParticipant(id, true);
    });
    connect(m_rejectButton, &QPushButton::clicked, this, [this] {
        const QString id = selectedParticipantId();
        if (!id.isEmpty())
            m_session->approveParticipant(id, false);
    });
    connect(m_kickButton, &QPushButton::clicked, this, [this] {
        const QString id = selectedParticipantId();
        if (!id.isEmpty())
            m_session->kickParticipant(id);
    });
    connect(m_banButton, &QPushButton::clicked, this, [this] {
        const QString id = selectedParticipantId();
        if (!id.isEmpty())
            m_session->banParticipant(id);
    });
    connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
    connect(m_participantsList, &QListWidget::itemSelectionChanged, this, [this] { refresh(); });
    connect(m_session, &TogetherSession::stateChanged, this, [this] { refresh(); });
    connect(m_session, &TogetherSession::errorOccurred, this, [this](const QString &error) {
        m_statusLabel->setText(error);
    });

    refresh();
}

QString TogetherDialog::selectedParticipantId() const
{
    QListWidgetItem *item = m_participantsList->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

bool TogetherDialog::selectedIsPending() const
{
    QListWidgetItem *item = m_participantsList->currentItem();
    return item ? item->data(Qt::UserRole + 1).toBool() : false;
}

void TogetherDialog::refresh()
{
    const bool active = m_session->isActive();
    m_statusLabel->setText(m_session->statusText().isEmpty()
                               ? tr("Not connected")
                               : m_session->statusText());
    m_codeLabel->setText(m_session->role() == TogetherSession::Role::Host
                             && !m_session->sessionCode().isEmpty()
                         ? tr("Join code: %1").arg(m_session->sessionCode())
                         : QString());
    m_createButton->setEnabled(!active);
    m_joinButton->setEnabled(!active);
    m_codeEdit->setEnabled(!active);
    m_leaveButton->setEnabled(active);

    const QString selectedId = selectedParticipantId();
    m_participantsList->clear();
    for (const QJsonValue &value : m_session->participants()) {
        const QJsonObject participant = value.toObject();
        const QString id = participant.value(QStringLiteral("id")).toString();
        const QString name = participant.value(QStringLiteral("name")).toString();
        const bool pending = participant.value(QStringLiteral("isPending")).toBool();
        const bool host = participant.value(QStringLiteral("isHost")).toBool();
        const QString label = host      ? tr("%1 (host)").arg(name)
                              : pending ? tr("%1 (waiting for approval)").arg(name)
                                        : name;
        auto *item = new QListWidgetItem(label, m_participantsList);
        item->setData(Qt::UserRole, id);
        item->setData(Qt::UserRole + 1, pending);
        if (id == selectedId)
            m_participantsList->setCurrentItem(item);
    }

    const bool isHost = m_session->role() == TogetherSession::Role::Host;
    const bool hasSelection = !selectedParticipantId().isEmpty();
    const bool pending = selectedIsPending();
    m_approveButton->setEnabled(isHost && hasSelection && pending);
    m_rejectButton->setEnabled(isHost && hasSelection && pending);
    m_kickButton->setEnabled(isHost && hasSelection && !pending);
    m_banButton->setEnabled(isHost && hasSelection && !pending);
}

} // namespace moodify
