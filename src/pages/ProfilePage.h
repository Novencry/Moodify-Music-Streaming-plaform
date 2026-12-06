#pragma once

#include <QWidget>

class AvatarWidget;
class QLabel;



class ProfilePage : public QWidget
{
    Q_OBJECT
public:
    explicit ProfilePage(QWidget *parent = nullptr);


    void setAccountName(const QString &name);

private:
    AvatarWidget *m_avatar = nullptr;
    QLabel *m_tagLabel = nullptr;
    QLabel *m_nameLabel = nullptr;
    QLabel *m_statsLabel = nullptr;
};
