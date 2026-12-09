#include "ToggleSwitch.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QtTest>

// Mirrors how SettingsPage builds its column: a search field, then one
// QFrame row per setting whose ToggleSwitch is created first and
// reparented into the row, scrolled inside a QScrollArea. Developer-only
// rows start hidden, like the Settings page with Developer mode off.
class TestToggleTab : public QObject
{
    Q_OBJECT

private:
    struct Page {
        QWidget window;
        QLineEdit *search = nullptr;
        QVector<ToggleSwitch *> toggles;
        QVector<QFrame *> rows;
    };

    static void build(Page &page, const QVector<bool> &developerOnly)
    {
        auto *root = new QVBoxLayout(&page.window);
        auto *scroll = new QScrollArea(&page.window);
        scroll->setWidgetResizable(true);
        auto *content = new QWidget(scroll);
        auto *column = new QVBoxLayout(content);
        page.search = new QLineEdit(content);
        column->addWidget(page.search);
        for (int i = 0; i < developerOnly.size(); ++i) {
            auto *toggle = new ToggleSwitch(content);
            auto *row = new QFrame(content);
            auto *layout = new QHBoxLayout(row);
            layout->addWidget(new QLabel(QStringLiteral("Row %1").arg(i), row), 1);
            toggle->setParent(row);
            layout->addWidget(toggle);
            column->addWidget(row);
            row->setVisible(!developerOnly.at(i));
            page.toggles.append(toggle);
            page.rows.append(row);
        }
        column->addStretch(1);
        scroll->setWidget(content);
        root->addWidget(scroll);
        page.window.resize(420, 260);
        page.window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page.window));
        page.window.activateWindow();
    }

    static QVector<ToggleSwitch *> tabThrough(Page &page, int presses)
    {
        QVector<ToggleSwitch *> reached;
        page.search->setFocus();
        for (int i = 0; i < presses; ++i) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            if (auto *toggle = qobject_cast<ToggleSwitch *>(QApplication::focusWidget()))
                reached.append(toggle);
        }
        return reached;
    }

private slots:
    void everyVisibleToggleIsReachedByTabInVisualOrder()
    {
        Page page;
        build(page, {false, false, true, false, true, false});
        const QVector<ToggleSwitch *> expected = {page.toggles[0], page.toggles[1],
                                                  page.toggles[3], page.toggles[5]};
        QCOMPARE(tabThrough(page, 4), expected);
    }

    void revealedDeveloperTogglesJoinTheTabChainInPlace()
    {
        Page page;
        build(page, {false, true, false, true});
        page.rows[1]->setVisible(true);
        page.rows[3]->setVisible(true);
        QCOMPARE(tabThrough(page, 4), page.toggles);
    }

    void spaceAndEnterFlipTheFocusedToggle()
    {
        Page page;
        build(page, {false});
        page.toggles[0]->setFocus();
        QVERIFY(!page.toggles[0]->isChecked());
        QTest::keyClick(page.toggles[0], Qt::Key_Space);
        QVERIFY(page.toggles[0]->isChecked());
        QTest::keyClick(page.toggles[0], Qt::Key_Return);
        QVERIFY(!page.toggles[0]->isChecked());
    }

    void disabledToggleIsSkipped()
    {
        Page page;
        build(page, {false, false, false});
        page.toggles[1]->setEnabled(false);
        const QVector<ToggleSwitch *> expected = {page.toggles[0], page.toggles[2]};
        QCOMPARE(tabThrough(page, 2), expected);
    }
};

QTEST_MAIN(TestToggleTab)
#include "tst_toggletab.moc"
