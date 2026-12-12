#include "CountryChartsManager.h"

#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QLineEdit>
#include <QStringListModel>
#include <QTest>
#include <QWidget>

using namespace moodify;

// Regression coverage for the global search bar's dropdown
// (CountryChartsManager): the original report was "click the search
// bar and the dropdown never shows / I can't type while it's open".
// Events are delivered straight to the bar with QTest (no OS-level
// cursor or foreground window required):
//   * focusing the empty bar shows the dropdown with the history,
//   * typed characters land in the bar (never swallowed by the
//     popup) and the popup stays up showing matching history
//     (Android while-typing suggestions parity; remote rows merge
//     in asynchronously and are covered by the parser test below,
//     not by network-dependent assertions here),
//   * Escape closes it and keeps it closed for that exact text,
//   * clicking the bar while open toggles it closed; clicking again
//     reopens it,
//   * the get_search_suggestions payload parser classifies text
//     queries and song/artist/album rows (playlists dropped).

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

    void typingShowsMatchingHistory()
    {
        m_bar->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->popup()->isVisible(), 2000);

        QTest::keyClicks(m_bar, QStringLiteral("a"));
        QCOMPARE(m_bar->text(), QStringLiteral("a"));
        // The popup stays up while typing (Android suggestions
        // parity) with the history entries containing the query —
        // "kundiman" and "after dark" contain 'a', "juice wrld"
        // does not. Remote rows may append later; the matching
        // history rows stay first regardless.
        QVERIFY(m_manager->popup()->isVisible());
        QTRY_COMPARE(m_manager->model()->data(m_manager->model()->index(0, 0)).toString(),
                     QStringLiteral("kundiman"));
        QCOMPARE(m_manager->model()->data(m_manager->model()->index(1, 0)).toString(),
                 QStringLiteral("after dark"));
        // Typing still lands in the bar, which keeps the focus.
        QVERIFY(m_bar->hasFocus());
    }

    void escapeDismissesForSameText()
    {
        m_bar->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->popup()->isVisible(), 2000);
        QTest::keyClicks(m_bar, QStringLiteral("a"));
        QVERIFY(m_manager->popup()->isVisible());

        QTest::keyClick(m_bar, Qt::Key_Escape);
        QVERIFY(!m_manager->popup()->isVisible());
        QCOMPARE(m_bar->text(), QStringLiteral("a"));

        // Retyping the exact dismissed text must not reopen it
        // (but a different text would). Drain past the 250ms
        // suggestion debounce to prove no fetch reopens it either.
        QTest::keyClick(m_bar, Qt::Key_Backspace);
        QCOMPARE(m_bar->text(), QStringLiteral(""));
        QTest::keyClicks(m_bar, QStringLiteral("a"));
        QCOMPARE(m_bar->text(), QStringLiteral("a"));
        QTest::qWait(400);
        QVERIFY(!m_manager->popup()->isVisible());
    }

    void clearingQueryRetiresSuggestionFetch()
    {
        keepSuggestionFetchOffline();
        m_bar->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(m_bar->hasFocus(), 1000);
        QTest::keyClicks(m_bar, QStringLiteral("a"));
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->suggestionGeneration() > 0, 2000);
        const quint64 inFlight = m_manager->suggestionGeneration();

        m_bar->clear();
        QVERIFY(m_manager->suggestionGeneration() > inFlight);
    }

    void submitRetiresSuggestionFetch()
    {
        keepSuggestionFetchOffline();
        m_bar->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(m_bar->hasFocus(), 1000);
        QTest::keyClicks(m_bar, QStringLiteral("a"));
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->suggestionGeneration() > 0, 2000);
        const quint64 inFlight = m_manager->suggestionGeneration();

        emit m_bar->returnPressed();
        QVERIFY(m_manager->suggestionGeneration() > inFlight);
    }

    void remoteSuggestionsParse()
    {
        // Canned get_search_suggestions payload mirroring the live
        // YouTube Music shape: text queries in section 0, then a
        // song (watch endpoint + videoId), an artist, an album, and
        // a playlist row that must be dropped.
        const QByteArray payload =
            "{\"contents\":[{\"searchSuggestionsSectionRenderer\":{\"contents\":[{\"searchSuggestionRenderer\":{"
            "\"suggestion\":{\"runs\":[{\"text\":\"abba\"}]}}},{\"searchSuggestionRenderer\":{\"suggestion\":{\"r"
            "uns\":[{\"text\":\"abba \"},{\"text\":\"songs\"}]}}}]}},{\"searchSuggestionsSectionRenderer\":{\"con"
            "tents\":[{\"musicResponsiveListItemRenderer\":{\"flexColumns\":[{\"musicResponsiveListItemFlexColumn"
            "Renderer\":{\"text\":{\"runs\":[{\"text\":\"Super Trouper\"}]}}},{\"musicResponsiveListItemFlexColum"
            "nRenderer\":{\"text\":{\"runs\":[{\"text\":\"Song\"},{\"text\":\" \\u2022 \"},{\"text\":\"ABBA\",\"n"
            "avigationEndpoint\":{\"browseEndpoint\":{\"browseId\":\"UC123\"}}},{\"text\":\" \\u2022 \"},{\"text"
            "\":\"208M plays\"}]}}},{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\""
            ":\"Super Trouper\",\"navigationEndpoint\":{\"browseEndpoint\":{\"browseId\":\"MPRE123\"}}}]}}}],\"th"
            "umbnail\":{\"musicThumbnailRenderer\":{\"thumbnail\":{\"thumbnails\":[{\"url\":\"https://example.com"
            "/small.jpg\",\"width\":60,\"height\":60},{\"url\":\"https://example.com/large.jpg\",\"width\":544,\""
            "height\":544}]}}},\"playlistItemData\":{\"videoId\":\"cBjAZvpJDQs\"},\"navigationEndpoint\":{\"watch"
            "Endpoint\":{\"videoId\":\"cBjAZvpJDQs\"}}}},{\"musicResponsiveListItemRenderer\":{\"flexColumns\":[{"
            "\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"ABBA\"}]}}},{\"musicR"
            "esponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"281M monthly audience\"}]}}}]"
            ",\"thumbnail\":{\"musicThumbnailRenderer\":{\"thumbnail\":{\"thumbnails\":[{\"url\":\"https://exampl"
            "e.com/artist.jpg\",\"width\":544,\"height\":544}]}}},\"navigationEndpoint\":{\"browseEndpoint\":{\"b"
            "rowseId\":\"UC123\",\"browseEndpointContextSupportedConfigs\":{\"browseEndpointContextMusicConfig\":"
            "{\"pageType\":\"MUSIC_PAGE_TYPE_ARTIST\"}}}}}},{\"musicResponsiveListItemRenderer\":{\"flexColumns\""
            ":[{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"ABBA Gold\"}]}}},{"
            "\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"Album\"},{\"text\":\""
            " \\u2022 \"},{\"text\":\"ABBA\"},{\"text\":\" \\u2022 \"},{\"text\":\"1992\"}]}}}],\"thumbnail\":{\""
            "musicThumbnailRenderer\":{\"thumbnail\":{\"thumbnails\":[{\"url\":\"https://example.com/album.jpg\","
            "\"width\":544,\"height\":544}]}}},\"navigationEndpoint\":{\"browseEndpoint\":{\"browseId\":\"MPRE456"
            "\",\"browseEndpointContextSupportedConfigs\":{\"browseEndpointContextMusicConfig\":{\"pageType\":\"M"
            "USIC_PAGE_TYPE_ALBUM\"}}}}}},{\"musicResponsiveListItemRenderer\":{\"flexColumns\":[{\"musicResponsi"
            "veListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"Top ABBA Playlist\"}]}}}],\"thumbnai"
            "l\":{\"musicThumbnailRenderer\":{\"thumbnail\":{\"thumbnails\":[{\"url\":\"https://example.com/playl"
            "ist.jpg\",\"width\":544,\"height\":544}]}}},\"navigationEndpoint\":{\"browseEndpoint\":{\"browseId\""
            ":\"VL123\",\"browseEndpointContextSupportedConfigs\":{\"browseEndpointContextMusicConfig\":{\"pageTy"
            "pe\":\"MUSIC_PAGE_TYPE_PLAYLIST\"}}}}}}]}}]}";

        QStringList queries;
        QList<SuggestionEntry> items;
        QVERIFY(CountryChartsManager::parseSearchSuggestions(payload, &queries, &items));
        QCOMPARE(queries, QStringList({QStringLiteral("abba"), QStringLiteral("abba songs")}));

        QCOMPARE(items.size(), 3);
        const SuggestionEntry &song = items.at(0);
        QCOMPARE(song.kind, SuggestionEntry::Kind::Song);
        QCOMPARE(song.track.id, QStringLiteral("cBjAZvpJDQs"));
        QCOMPARE(song.track.title, QStringLiteral("Super Trouper"));
        QCOMPARE(song.track.artist, QStringLiteral("ABBA"));
        QCOMPARE(song.track.album, QStringLiteral("Super Trouper"));
        QCOMPARE(song.track.albumId, QStringLiteral("MPRE123"));
        QCOMPARE(song.track.artworkUrl, QStringLiteral("https://example.com/large.jpg"));
        QCOMPARE(song.subtext, QStringLiteral("ABBA \u2022 Super Trouper"));
        QVERIFY(!song.track.explicitFlag);

        const SuggestionEntry &artist = items.at(1);
        QCOMPARE(artist.kind, SuggestionEntry::Kind::Artist);
        QCOMPARE(artist.text, QStringLiteral("ABBA"));
        QCOMPARE(artist.queryText, QStringLiteral("ABBA"));

        const SuggestionEntry &album = items.at(2);
        QCOMPARE(album.kind, SuggestionEntry::Kind::Album);
        QCOMPARE(album.text, QStringLiteral("ABBA Gold"));
        QCOMPARE(album.subtext, QStringLiteral("ABBA \u2022 1992"));
        QCOMPARE(album.queryText, QStringLiteral("ABBA ABBA Gold"));

        QVERIFY(!CountryChartsManager::parseSearchSuggestions(
            QByteArrayLiteral("not json"), &queries, &items));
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
    // The suggestions fetch goes through the manager's own network
    // object; a dead local proxy makes it fail on this machine.
    void keepSuggestionFetchOffline()
    {
        auto *network = m_manager->findChild<QNetworkAccessManager *>();
        QVERIFY(network);
        network->setProxy(QNetworkProxy(QNetworkProxy::HttpProxy, QStringLiteral("127.0.0.1"), 9));
    }

    QWidget *m_window = nullptr;
    QLineEdit *m_bar = nullptr;
    CountryChartsManager *m_manager = nullptr;
};

QTEST_MAIN(tst_dropdown)
#include "tst_dropdown.moc"
