#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace moodify {

class TogetherSession;

// Together listening-room panel: host a session (share the join
// code), join one by code, see who's in the room, and approve or
// remove pending guests. Modeless so playback stays controllable
// while the panel is open.
class TogetherDialog : public QDialog
{
    Q_OBJECT
public:
    explicit TogetherDialog(TogetherSession *session, QWidget *parent = nullptr);

private:
    void refresh();
    QString selectedParticipantId() const;
    bool selectedIsPending() const;

    TogetherSession *m_session = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_codeLabel = nullptr;
    QLineEdit *m_serverEdit = nullptr;
    QLineEdit *m_nameEdit = nullptr;
    QLineEdit *m_codeEdit = nullptr;
    QCheckBox *m_allowAddCheck = nullptr;
    QCheckBox *m_allowControlCheck = nullptr;
    QCheckBox *m_requireApprovalCheck = nullptr;
    QPushButton *m_createButton = nullptr;
    QPushButton *m_joinButton = nullptr;
    QPushButton *m_leaveButton = nullptr;
    QPushButton *m_approveButton = nullptr;
    QPushButton *m_rejectButton = nullptr;
    QPushButton *m_kickButton = nullptr;
    QPushButton *m_banButton = nullptr;
    QListWidget *m_participantsList = nullptr;
};

} // namespace moodify
