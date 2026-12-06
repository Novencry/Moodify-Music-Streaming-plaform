#pragma once

#include <QString>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QVBoxLayout;



class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(QWidget *parent = nullptr);

signals:
    void openEqualizerRequested();

private:
    struct Row {
        QWidget *widget = nullptr;
        QString keywords;
    };

    void addSection(const QString &title);
    void addRow(const QString &title, const QString &subtitle, QWidget *control,
                const QString &extraKeywords = {});
    void addToggleRow(const QString &title, const QString &subtitle, bool checked,
                      const QString &extraKeywords = {}, const QString &settingsKey = {});
    void filterRows(const QString &text);

    QVBoxLayout *m_column = nullptr;
    QLineEdit *m_search = nullptr;
    QVector<Row> m_rows;
};
