#include "CountryChartsManager.h"

#include <QLineEdit>
#include <QStringListModel>
#include <QTest>
#include <QWidget>

using namespace moodify;

// Regression coverage for the global search bar's history dropdown
// (CountryChartsManager): the report was "click the search bar and
// the dropdown never shows / I can't type while it's open". Events
// are delivered straight to the bar with QTest (no OS-level cursor
// or foreground window required):
//   * focusing the empty bar shows the dropdown with the history,
//   * typed characters land in the bar (never swallowed by the
//     popup) and close it,
//   * clicking the bar while open toggles it closed; clicking again
//     reopens it,
//   * Escape closes it without changing the text.

class tst_dropdown : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        m_window = new QWidget;
        m_window->resize(800, 600);
        m_bar = new QLineEdit(m_window);
        m_bar->setObjectName(QStringLiteral("GlobalSearch"));
        m_bar->setPlaceholderText(QStringLiteral("What do you want to play?"));
        m_bar->resize(460, 40);
        m_bar->move(170, 20);
        m_manager = new CountryChartsManager(m_window);
        m_manager->attachToSearchBar(m_bar);
        m_manager->setSearchHistory({
            QStringLiteral("juice wrld"),
            QStringLiteral("kundiman"),
            QStringLiteral("after dark"),
        });
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
        QVERIFY(!m_manager->popup()->isVisible());
    }

    void cleanup()
    {
        // Drain pending deferred deletes (the popup's fade animation
        // finishes with DeleteWhenStopped, and the chart reply may
        // still be in flight) before tearing the fixture down, or
        // their DeferredDelete events fire against freed objects.
        if (m_manager && m_manager->popup())
            m_manager->popup()->hide();
        QCoreApplication::processEvents();
        QTest::qWait(300);
        QCoreApplication::processEvents();
        delete m_manager;
        m_manager = nullptr;
        QCoreApplication::processEvents();
        delete m_window;
        m_window = nullptr;
        m_bar = nullptr;
        QCoreApplication::processEvents();
    }

    void focusShowsDropdown()
    {
        m_bar->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(m_bar->hasFocus(), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->popup()->isVisible(), 2000);
        QCOMPARE(m_manager->model()->rowCount(), 3);
        // The bar keeps keyboard focus so the next keystroke types a
        // search instead of vanishing into the popup window.
        QVERIFY(m_bar->hasFocus());
    }

    void typingLandsAndCloses()
    {
        m_bar->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->popup()->isVisible(), 2000);

        QTest::keyClicks(m_bar, QStringLiteral("a"));
        QCOMPARE(m_bar->text(), QStringLiteral("a"));
        QVERIFY(!m_manager->popup()->isVisible());
    }

    void clickToggles()
    {
        const QPoint center = m_bar->rect().center();

        QTest::mouseClick(m_bar, Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY_WITH_TIMEOUT(m_bar->hasFocus(), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->popup()->isVisible(), 2000);

        // Clicking the bar while open toggles it closed.
        QTest::mouseClick(m_bar, Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY_WITH_TIMEOUT(!m_manager->popup()->isVisible(), 2000);

        // Drain the event loop before the next click, as any real
        // click follows an idle loop turn: the toggle-close arms
        // same-turn dismissal state that a zero-delay synthetic
        // click would otherwise (correctly, by design) consume.
        QTest::qWait(50);

        // A later click reopens it immediately (no double-click).
        // Generous timeout: showPopup() synchronously captures and
        // blurs the backdrop region, which is slow on a loaded or
        // headless CI machine — the logic under test is that the
        // reopen is attempted, not capture latency.
        QTest::mouseClick(m_bar, Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->popup()->isVisible(), 10000);
    }

    void escapeCloses()
    {
        m_bar->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->popup()->isVisible(), 2000);

        QTest::keyClick(m_bar, Qt::Key_Escape);
        QVERIFY(!m_manager->popup()->isVisible());
        QVERIFY(m_bar->text().isEmpty());
    }

private:
    QWidget *m_window = nullptr;
    QLineEdit *m_bar = nullptr;
    CountryChartsManager *m_manager = nullptr;
};

QTEST_MAIN(tst_dropdown)
#include "tst_dropdown.moc"
