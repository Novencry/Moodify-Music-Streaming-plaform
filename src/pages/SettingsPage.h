#pragma once

#include <QString>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QVBoxLayout;
class ToggleSwitch;



class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(QWidget *parent = nullptr);

signals:
    void openEqualizerRequested();
    void openProfileRequested();
    // Display/social toggles whose effect lives outside this page
    // (now-playing panel behavior, announcements, Discord sharing,
    // profile sections) re-read their QSettings value on this.
    void settingsChanged();

private:
    struct Row {
        QWidget *widget = nullptr;
        QString keywords;
        bool developerOnly = false;
    };

    void addSection(const QString &title, bool developerOnly = false);
    void addRow(const QString &title, const QString &subtitle, QWidget *control,
                const QString &extraKeywords = {}, bool developerOnly = false);
    ToggleSwitch *addToggleRow(const QString &title, const QString &subtitle, bool checked,
                               const QString &extraKeywords = {},
                               const QString &settingsKey = {}, bool developerOnly = false);
    void filterRows(const QString &text);

    QVBoxLayout *m_column = nullptr;
    QLineEdit *m_search = nullptr;
    QVector<Row> m_rows;
    QVector<QWidget *> m_developerSections;
    bool m_developerMode = false;
};
