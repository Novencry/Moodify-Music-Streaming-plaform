#pragma once

#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QVBoxLayout;
class ToggleSwitch;
namespace moodify {
struct AppContext;
}



class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(moodify::AppContext &context, QWidget *parent = nullptr);
    // Re-reads what can also change outside this page.
    void refresh();

signals:
    void openEqualizerRequested();
    void openProfileRequested();
    // Display/social toggles whose effect lives outside this page
    // (now-playing panel behavior, announcements, Discord sharing,
    // profile sections) re-read their QSettings value on this.
    void minimalThemeChanged();
    void settingsChanged();
    void themeModeChanged();
    void fontScaleChanged();
    // UI language changed (translator already reinstalled live); the
    // main window recreates itself so every widget retranslates.
    void languageChanged();

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct Section {
        QWidget *header = nullptr;
        QString title;
        bool developerOnly = false;
    };
    struct Row {
        QWidget *widget = nullptr;
        QString keywords;
        bool developerOnly = false;
        int section = -1;
    };

    void addSection(const QString &title, bool developerOnly = false);
    void addRow(const QString &title, const QString &subtitle, QWidget *control,
                const QString &extraKeywords = {}, bool developerOnly = false);
    ToggleSwitch *addToggleRow(const QString &title, const QString &subtitle, bool checked,
                               const QString &extraKeywords = {},
                               const QString &settingsKey = {}, bool developerOnly = false);
    void moveDeveloperSettingsLast(int developerSection);
    void filterRows(const QString &text);
    // Discord voice bot setup and pairing (SettingsDiscordBot.cpp).
    void addDiscordBotSection(QWidget *columnWidget);

    moodify::AppContext &m_context;
    QVBoxLayout *m_column = nullptr;
    QLineEdit *m_search = nullptr;
    QVector<Row> m_rows;
    QVector<Section> m_sections;
    QLabel *m_noResults = nullptr;
    QVector<std::function<void()>> m_refreshers;
    std::function<void()> m_restartDiscordBot;
    bool m_developerMode = false;
};
