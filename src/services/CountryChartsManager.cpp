#include "CountryChartsManager.h"

#include "Theme.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QDateTime>
#include <QEvent>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QListView>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QScreen>
#include <QScrollBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QStringListModel>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace moodify {
namespace {

// Frosted-glass backdrop: downscale+upscale blur (two passes) plus a
// gentle desaturation of whatever is behind the popup, so the panel
// reads as real translucent frosted glass over the live UI. The
// caller supplies the already-captured region (see showPopup): a
// whole-desktop QScreen::grabWindow(0) capture can stall for seconds
// on Windows while DWM is busy compositing, which froze the GUI
// thread inside showPopup and made the dropdown appear to never
// show (a click queued during the stall then toggled it straight
// back shut). The popup only ever covers the search bar's own
// window, so capturing that window is both sufficient and prompt.
QPixmap frostedBlurOf(const QPixmap &shot)
{
    if (shot.isNull())
        return {};
    // Two aggressive downscale passes (~1/32 total): the popup sits
    // over cards/text, so the blur has to melt shapes completely —
    // a mild blur leaves card edges and lettering readable through
    // the glass, which reads as broken transparency, not frost.
    QImage small = shot.toImage().scaled(qMax(1, shot.width() / 16),
                                          qMax(1, shot.height() / 16),
                                          Qt::IgnoreAspectRatio,
                                          Qt::SmoothTransformation);
    small = small.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < small.height(); ++y) {
        for (int x = 0; x < small.width(); ++x) {
            const QColor c = small.pixelColor(x, y);
            const int lum = (c.red() * 299 + c.green() * 587 + c.blue() * 114) / 1000;
            small.setPixelColor(x, y,
                                QColor(int(c.red() + (lum - c.red()) * 0.5),
                                       int(c.green() + (lum - c.green()) * 0.5),
                                       int(c.blue() + (lum - c.blue()) * 0.5)));
        }
    }
    const QImage tiny = small.scaled(qMax(1, small.width() / 2),
                                      qMax(1, small.height() / 2),
                                      Qt::IgnoreAspectRatio,
                                      Qt::SmoothTransformation);
    const QImage blurred = tiny.scaled(shot.size(), Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
    return QPixmap::fromImage(blurred);
}

// Opt-in diagnostics for the search-bar dropdown focus dance
// (MOODIFY_DROPDOWN_DEBUG=1): synthetic-event tests did not
// reproduce real Windows activation behavior, so the exact
// focus/show/hide sequence is logged from the live app instead.
bool dropdownDebugEnabled()
{
    static const bool enabled =
        qEnvironmentVariableIntValue("MOODIFY_DROPDOWN_DEBUG") != 0;
    return enabled;
}
QString focusWidgetName()
{
    const QWidget *focus = QApplication::focusWidget();
    if (!focus)
        return QStringLiteral("<none>");
    return focus->objectName().isEmpty()
        ? QString::fromLatin1(focus->metaObject()->className())
        : focus->objectName();
}

// Custom roles carrying the row kind/subtitle the delegate paints;
// DisplayRole remains the single-line text for accessibility/tests.
enum SearchPopupRole {
    SubtitleRole = Qt::UserRole + 1,
    KindRole,
};

// QListModel over SuggestionEntry rows (history / remote query /
// recommended song, artist, album). Replaces the old QStringListModel
// now that rows carry a kind, a subtitle, and (for songs) a Track.
class SearchPopupModel final : public QAbstractListModel
{
public:
    explicit SearchPopupModel(QObject *parent = nullptr)
        : QAbstractListModel(parent)
    {
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : m_entries.size();
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
            return {};
        const SuggestionEntry &entry = m_entries.at(index.row());
        if (role == Qt::DisplayRole || role == Qt::EditRole)
            return entry.text;
        if (role == SubtitleRole)
            return entry.subtext;
        if (role == KindRole)
            return static_cast<int>(entry.kind);
        return {};
    }

    void setEntries(const QList<SuggestionEntry> &entries)
    {
        if (entries.size() == m_entries.size()) {
            bool same = true;
            for (int i = 0; i < entries.size() && same; ++i) {
                const SuggestionEntry &a = entries.at(i);
                const SuggestionEntry &b = m_entries.at(i);
                same = a.kind == b.kind && a.text == b.text
                    && a.subtext == b.subtext && a.queryText == b.queryText
                    && a.track.id == b.track.id;
            }
            if (same)
                return;
        }
        beginResetModel();
        m_entries = entries;
        endResetModel();
    }

private:
    QList<SuggestionEntry> m_entries;
};

// App-like suggestion rows: search icon tile, semibold title, soft hover
// and accent-tint selection. Ink colors follow the popup surface (dark
// text on the light sanded glass, light text on dark glass).
class SearchSuggestionDelegate final : public QStyledItemDelegate
{
public:
    explicit SearchSuggestionDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const QString text = index.data(Qt::DisplayRole).toString();
        const bool selected = option.state & QStyle::State_Selected;
        const bool hover = option.state & QStyle::State_MouseOver;
        const bool dark = Theme::darkMode();
        const QColor ink = dark ? Theme::text() : QColor(0x1D, 0x1D, 0x1F);
        const QColor mutedInk = dark ? Theme::muted() : QColor(0x55, 0x56, 0x5E);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);

        const QRect row = option.rect.adjusted(6, 3, -6, -3);
        if (selected || hover) {
            QPainterPath path;
            path.addRoundedRect(row, 8, 8);
            if (selected) {
                QColor bg = Theme::accent();
                bg.setAlpha(36);
                painter->fillPath(path, bg);
                painter->setPen(
                    QColor(Theme::accent().red(), Theme::accent().green(),
                           Theme::accent().blue(), 110));
                painter->drawPath(path);
            } else {
                painter->fillPath(path, dark ? QColor(255, 255, 255, 14)
                                             : QColor(0, 0, 0, 10));
            }
        }

        const auto kind = static_cast<SuggestionEntry::Kind>(index.data(KindRole).toInt());
        const QString iconName =
            kind == SuggestionEntry::Kind::Song || kind == SuggestionEntry::Kind::Album
                ? QStringLiteral("music")
                : kind == SuggestionEntry::Kind::Artist
                    ? QStringLiteral("mic")
                    : QStringLiteral("search");
        const QRect tile(option.rect.x() + 16, option.rect.center().y() - 14, 28, 28);
        const QPixmap icon = Theme::iconPixmap(iconName, mutedInk, 16);
        painter->drawPixmap(tile.center() - QPoint(icon.width() / 2, icon.height() / 2),
                            icon);

        const int tx = tile.right() + 12;
        const int avail = qMax(10, option.rect.right() - tx - 14);
        const QString subtitle = index.data(SubtitleRole).toString();
        const QFont titleFont = Theme::font(13, QFont::DemiBold);
        const QString shownTitle =
            QFontMetrics(titleFont).elidedText(text, Qt::ElideRight, avail);
        painter->setFont(titleFont);
        painter->setPen(ink);
        if (subtitle.isEmpty()) {
            painter->drawText(QRect(tx, option.rect.y(), avail, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft, shownTitle);
        } else {
            // Two-line row (recommended song/artist/album): title on
            // top, muted "Artist • Album" style subtitle below.
            painter->drawText(QRect(tx, option.rect.y() + 7, avail, 22),
                              Qt::AlignVCenter | Qt::AlignLeft, shownTitle);
            const QFont subFont = Theme::font(11, QFont::Normal);
            const QString shownSub =
                QFontMetrics(subFont).elidedText(subtitle, Qt::ElideRight, avail);
            painter->setFont(subFont);
            painter->setPen(mutedInk);
            painter->drawText(QRect(tx, option.rect.y() + 30, avail, 18),
                              Qt::AlignVCenter | Qt::AlignLeft, shownSub);
        }

        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override
    {
        Q_UNUSED(option);
        // Single-line text rows are 44px; rows with a subtitle
        // (recommended songs/artists/albums) carry two text lines.
        return QSize(420, index.data(SubtitleRole).toString().isEmpty() ? 44 : 58);
    }
};

// Flush-mounted frosted popup: square top corners joining the search
// pill, rounded bottom, blurred backdrop capture under a translucent
// tint (same gradient stops at the seam as the bar's
// [dropdownOpen] QSS in Theme.cpp), accent outline on the sides/bottom.
//
// The window is a plain QWidget that paints the frost itself (the
// proven CreateMenuPopover pattern), with the QListView as a
// transparent child. The previous QListView-subclass version never
// showed its background: painting the frost in the list's own
// paintEvent and then calling QListView::paintEvent left the popup
// fully transparent with rows floating over the page.
class SearchHistoryPopup final : public QWidget
{
public:
    explicit SearchHistoryPopup()
    {
        // NOT a top-level window: attachToSearchBar() reparents this
        // panel into the search bar's window as a plain child
        // overlay. A separate Qt::Popup window steals OS activation
        // on show (WA_ShowWithoutActivating does not prevent it on
        // Windows), which un-focuses the search bar — its text
        // caret vanishes and typing goes to the popup. As a child
        // overlay nothing here can take activation or focus, so the
        // bar keeps its caret and keyboard at all times.
        setWindowFlags(Qt::Widget);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_NoSystemBackground);
        setAutoFillBackground(false);
        // Exact height is set per-show; don't let the contents' implied
        // minimum size (all rows) stretch the popup past it.
        setMinimumSize(0, 0);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        m_list = new QListView(this);
        m_list->setObjectName(QStringLiteral("SearchCompleterPopup"));
        m_list->setAttribute(Qt::WA_NoSystemBackground);
        m_list->setAutoFillBackground(false);
        m_list->viewport()->setAutoFillBackground(false);
        m_list->viewport()->setAttribute(Qt::WA_NoSystemBackground);
        QPalette viewportPal = m_list->viewport()->palette();
        viewportPal.setBrush(QPalette::Base, Qt::transparent);
        viewportPal.setBrush(QPalette::Window, Qt::transparent);
        m_list->viewport()->setPalette(viewportPal);
        QPalette listPal = m_list->palette();
        listPal.setBrush(QPalette::Base, Qt::transparent);
        listPal.setBrush(QPalette::Window, Qt::transparent);
        m_list->setPalette(listPal);
        // Row clicks must not steal keyboard focus from the search bar;
        // key navigation is handled by the bar's event filter.
        m_list->setFocusPolicy(Qt::NoFocus);
        m_list->viewport()->setFocusPolicy(Qt::NoFocus);
        m_list->setFrameShape(QFrame::NoFrame);
        // Rows are 44px (text) or 58px (with subtitle); uniform sizes
        // would force one height on both.
        m_list->setUniformItemSizes(false);
        m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setSelectionMode(QAbstractItemView::SingleSelection);
        // Scrollbars take focus on window activation by default;
        // with every widget here NoFocus, the search bar stays the
        // keyboard owner and its caret stays visible.
        if (QScrollBar *scrollBar = m_list->verticalScrollBar())
            scrollBar->setFocusPolicy(Qt::NoFocus);
        if (QScrollBar *scrollBar = m_list->horizontalScrollBar())
            scrollBar->setFocusPolicy(Qt::NoFocus);
        m_list->setMouseTracking(true);
        m_list->viewport()->setMouseTracking(true);
        m_list->setItemDelegate(new SearchSuggestionDelegate(m_list));
        layout->addWidget(m_list);

        // Child widgets default to visible=true and would appear
        // with the parent window; the panel only shows on demand.
        hide();
    }

    QListView *list() const { return m_list; }

    void setBackdrop(const QPixmap &pixmap) { m_backdrop = pixmap; }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event);
        if (isVisible()) {
            QPainter painter(this);
            if (painter.isActive()) {
                painter.setRenderHint(QPainter::Antialiasing);
                // Clear outside the rounded shape first (DestinationOut
                // erases to fully transparent) so the corners show the
                // window behind, not black.
                painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
                painter.fillRect(rect(), QColor(0, 0, 0, 255));
                painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

                const QRectF rr = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
                // Fill path on exact rect coords (not the half-pixel
                // stroke inset): a 0.5-inset fill leaves the top row
                // half-unpainted, showing the window backdrop as a
                // bright seam line against the pill.
                const QRectF rf = QRectF(rect());
                const qreal radius = 16;
                QPainterPath path;
                path.moveTo(rf.left(), rf.top());
                path.lineTo(rf.right(), rf.top());
                path.lineTo(rf.right(), rf.bottom() - radius);
                // Quarter-circles via cubics (kappa ≈ 0.5523): arcTo's
                // sweep direction here threw the corners into spikes
                // below the bottom edge instead of rounding them.
                const qreal k = radius * 0.5523;
                path.cubicTo(rf.right(), rf.bottom() - radius + k,
                             rf.right() - radius + k, rf.bottom(),
                             rf.right() - radius, rf.bottom());
                path.lineTo(rf.left() + radius, rf.bottom());
                path.cubicTo(rf.left() + radius - k, rf.bottom(),
                             rf.left(), rf.bottom() - radius + k,
                             rf.left(), rf.bottom() - radius);
                path.closeSubpath();

                // Strong tint over the blurred capture: at panel-like
                // alphas (~110) high-contrast cards behind the popup
                // would shine straight through. These stops match the
                // seam colors in Theme's GlobalSearch QSS.
                QColor topTint;
                QColor bottomTint;
                if (Theme::minimal()) {
                    topTint = bottomTint = Theme::surface(); // flat, like the open bar
                } else if (Theme::darkMode()) {
                    topTint = Theme::surface();
                    topTint.setAlpha(238);
                    bottomTint = Theme::surface();
                    bottomTint.setAlpha(224);
                } else {
                    topTint = QColor(255, 255, 255, 205);
                    bottomTint = QColor(255, 255, 255, 188);
                }

                if (!m_backdrop.isNull()) {
                    painter.save();
                    painter.setClipPath(path);
                    painter.drawPixmap(
                        QRectF(rect()), m_backdrop,
                        QRectF(0, 0, m_backdrop.width(), m_backdrop.height()));
                    painter.restore();
                }
                QLinearGradient tint(QPointF(0, 0), QPointF(0, height()));
                tint.setColorAt(0.0, topTint);
                tint.setColorAt(1.0, bottomTint);
                painter.fillPath(path, tint);

                // Accent outline on sides/bottom only. The top edge
                // is the seam with the bar: stroking it (even when
                // repainted over) left a bright accent line reading
                // as a gap. Without a top stroke, the pill's bottom
                // seam color meets the panel's top tint seamlessly.
                QPainterPath stroke;
                stroke.moveTo(rr.left(), rr.top());
                stroke.lineTo(rr.left(), rr.bottom() - radius);
                stroke.cubicTo(rr.left(), rr.bottom() - radius + k,
                               rr.left() + radius - k, rr.bottom(),
                               rr.left() + radius, rr.bottom());
                stroke.lineTo(rr.right() - radius, rr.bottom());
                stroke.cubicTo(rr.right() - radius + k, rr.bottom(),
                               rr.right(), rr.bottom() - radius + k,
                               rr.right(), rr.bottom() - radius);
                stroke.lineTo(rr.right(), rr.top());
                // The same line as the bar's border.
                painter.setPen(QPen(Theme::minimal() ? Theme::text() : Theme::accent(), 1));
                painter.drawPath(stroke);
            }
        }
    }

private:
    QPixmap m_backdrop;
    QListView *m_list = nullptr;
};

} // namespace

CountryChartsManager::CountryChartsManager(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
    , m_model(new SearchPopupModel(this))
    , m_popup(new SearchHistoryPopup)
{
    m_popupList = static_cast<SearchHistoryPopup *>(m_popup.data())->list();
    m_popupList->setModel(m_model);
    m_popup->installEventFilter(this);
    // Key events that somehow land on the popup/list/viewport
    // (activation via a mouse press inside it) are forwarded to the
    // search bar in eventFilter() instead of being swallowed.
    m_popupList->installEventFilter(this);
    m_popupList->viewport()->installEventFilter(this);
    connect(m_popupList, &QListView::clicked, this, [this](const QModelIndex &index) {
        activateRow(index.row());
    });
    // Debounce remote suggestion fetches while typing (Android fetches
    // per keystroke via flatMapLatest cancellation; the PC equivalent
    // is a short settle timer plus generation-guarded replies, which
    // avoids a network request per character).
    m_suggestionDebounce = new QTimer(this);
    m_suggestionDebounce->setSingleShot(true);
    m_suggestionDebounce->setInterval(250);
    connect(m_suggestionDebounce, &QTimer::timeout, this, [this] {
        if (!m_searchBar || !suggestionsAllowed())
            return;
        const QString query = m_searchBar->text().trimmed();
        if (!query.isEmpty() && query != m_remoteQuery)
            fetchSuggestions(query);
    });
    // The panel is a child overlay (no OS-level auto-hide like a
    // Qt::Popup window had): watch presses application-wide and
    // close when one lands outside both the panel and the bar.
    if (QCoreApplication::instance())
        QCoreApplication::instance()->installEventFilter(this);
}

CountryChartsManager::~CountryChartsManager()
{
    if (QCoreApplication::instance())
        QCoreApplication::instance()->removeEventFilter(this);
    if (m_reply) {
        // Synchronous delete, not deleteLater: this destructor runs
        // as part of the parent's child teardown, which destroys
        // m_network (the reply's parent) right after us — a queued
        // DeferredDelete for the reply would then fire against
        // freed objects. Disconnect first so the aborted reply's
        // finished() cannot run the parse lambda against this
        // half-destroyed object (same pattern as refresh()).
        m_reply->disconnect(this);
        m_reply->abort();
        delete m_reply;
        m_reply = nullptr;
    }
    if (m_suggestionReply) {
        m_suggestionReply->disconnect(this);
        m_suggestionReply->abort();
        delete m_suggestionReply;
        m_suggestionReply = nullptr;
    }
    if (m_popup) {
        // Destroy any fade/slide groups synchronously for the same
        // reason: a DeleteWhenStopped group that just finished has
        // a DeferredDelete queued, and deleting the popup (their
        // parent) underneath it leaves that event dangling.
        const auto groups = m_popup->findChildren<QParallelAnimationGroup *>();
        for (QParallelAnimationGroup *group : groups) {
            group->stop();
            delete group;
        }
        // The panel is parented to the bar's window; unparent first
        // so the window's own teardown cannot delete it twice.
        m_popup->setParent(nullptr);
        delete m_popup;
        m_popup = nullptr;
    }
}

void CountryChartsManager::setCountry(const QString &country)
{
    const QString trimmed = country.trimmed();
    m_country = trimmed.isEmpty() ? QStringLiteral("philippines") : trimmed;
    refresh();
}

QString CountryChartsManager::storefrontCodeForCountry(const QString &country)
{
    const QString normalized = country.trimmed().toLower();
    if (normalized.size() == 2)
        return normalized;

    static const QHash<QString, QString> codes = {
        {QStringLiteral("philippines"), QStringLiteral("ph")},
        {QStringLiteral("united states"), QStringLiteral("us")},
        {QStringLiteral("usa"), QStringLiteral("us")},
        {QStringLiteral("america"), QStringLiteral("us")},
        {QStringLiteral("united kingdom"), QStringLiteral("gb")},
        {QStringLiteral("uk"), QStringLiteral("gb")},
        {QStringLiteral("japan"), QStringLiteral("jp")},
        {QStringLiteral("south korea"), QStringLiteral("kr")},
        {QStringLiteral("korea"), QStringLiteral("kr")},
        {QStringLiteral("china"), QStringLiteral("cn")},
        {QStringLiteral("taiwan"), QStringLiteral("tw")},
        {QStringLiteral("hong kong"), QStringLiteral("hk")},
        {QStringLiteral("singapore"), QStringLiteral("sg")},
        {QStringLiteral("malaysia"), QStringLiteral("my")},
        {QStringLiteral("indonesia"), QStringLiteral("id")},
        {QStringLiteral("thailand"), QStringLiteral("th")},
        {QStringLiteral("vietnam"), QStringLiteral("vn")},
        {QStringLiteral("india"), QStringLiteral("in")},
        {QStringLiteral("australia"), QStringLiteral("au")},
        {QStringLiteral("canada"), QStringLiteral("ca")},
        {QStringLiteral("germany"), QStringLiteral("de")},
        {QStringLiteral("france"), QStringLiteral("fr")},
        {QStringLiteral("spain"), QStringLiteral("es")},
        {QStringLiteral("italy"), QStringLiteral("it")},
        {QStringLiteral("brazil"), QStringLiteral("br")},
        {QStringLiteral("mexico"), QStringLiteral("mx")},
    };
    return codes.value(normalized, QStringLiteral("ph"));
}

void CountryChartsManager::setSearchHistory(const QStringList &history)
{
    if (m_history == history)
        return;
    m_history = history;
    // Defer: this can be reached while the popup is being torn down
    // (activation -> MainWindow -> SearchPage -> historyChanged).
    QTimer::singleShot(0, this, [this] { rebuildModel(); });
}

void CountryChartsManager::attachToSearchBar(QLineEdit *searchBar)
{
    if (!searchBar)
        return;
    if (m_searchBar && m_searchBar != searchBar) {
        m_searchBar->removeEventFilter(this);
        disconnect(m_searchBar, nullptr, this, nullptr);
    }
    m_searchBar = searchBar;
    // Reparent the panel into the bar's window as a child overlay:
    // a top-level popup window steals OS activation on show, which
    // hides the bar's caret. As a child it can never take focus.
    if (m_popup && m_searchBar->window()
        && m_popup->parent() != m_searchBar->window()) {
        m_popup->setParent(m_searchBar->window());
        m_popup->setWindowFlags(Qt::Widget);
    }
    m_searchBar->installEventFilter(this);
    connect(m_searchBar, &QLineEdit::returnPressed, this,
            [this] { cancelSuggestionFetch(); });
    // Typing keeps the popup up with Android-style suggestions:
    // matching history rebuilds instantly, remote results merge in
    // when the debounced, generation-guarded fetch lands. Clearing
    // the text does not reopen a closed popup on its own — a click
    // or fresh focus does; an open popup just falls back to history.
    connect(m_searchBar, &QLineEdit::textChanged, this,
            [this](const QString &text) {
                rebuildPopupEntries();
                const QString query = text.trimmed();
                if (query.isEmpty()) {
                    cancelSuggestionFetch();
                    return;
                }
                scheduleSuggestionFetch(query);
                if (!suggestionsAllowed())
                    return;
                if (m_popup && m_popup->isVisible())
                    updatePopupGeometry();
                else if (m_model->rowCount() > 0)
                    showPopup();
            });
    rebuildModel();
    if (m_tracks.isEmpty() && !m_reply)
        refresh();
}

void CountryChartsManager::setDropdownOpen(bool open)
{
    if (!m_searchBar)
        return;
    if (m_searchBar->property("dropdownOpen").toBool() == open)
        return;
    m_searchBar->setProperty("dropdownOpen", open);
    if (QStyle *style = m_searchBar->style()) {
        style->unpolish(m_searchBar);
        style->polish(m_searchBar);
    }
}

bool CountryChartsManager::eventFilter(QObject *watched, QEvent *event)
{
    // Outside-click close (the overlay panel has no OS auto-hide):
    // a press outside both the panel and the bar closes it. The
    // event itself is left alone so the click still reaches its
    // target underneath.
    if (event->type() == QEvent::MouseButtonPress && m_popup && m_popup->isVisible()
        && m_searchBar) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const QPoint globalPos = mouse->globalPosition().toPoint();
        const QRect popupGlobal(m_popup->mapToGlobal(QPoint(0, 0)), m_popup->size());
        const QRect barGlobal(m_searchBar->mapToGlobal(QPoint(0, 0)), m_searchBar->size());
        if (!popupGlobal.contains(globalPos) && !barGlobal.contains(globalPos))
            hidePopup();
    }

    if (watched == m_popup) {
        if (event->type() == QEvent::Hide) {
            if (dropdownDebugEnabled())
                qInfo() << "DD popup Hide; barHasFocus"
                        << (m_searchBar && m_searchBar->hasFocus())
                        << "focusW" << focusWidgetName();
            m_lastDismissedMs = QDateTime::currentMSecsSinceEpoch();
            if (m_searchBar) {
                m_dismissedText = m_searchBar->text();
                m_hasDismissedText = true;
            }
            m_dismissedThisTurn = true;
            ++m_dismissCount;
            QTimer::singleShot(0, this, [this] { m_dismissedThisTurn = false; });
            setDropdownOpen(false);
        } else if (event->type() == QEvent::Show) {
            if (dropdownDebugEnabled())
                qInfo() << "DD popup Show; barHasFocus"
                        << (m_searchBar && m_searchBar->hasFocus())
                        << "focusW" << focusWidgetName();
            setDropdownOpen(true);
            // Windows activation of a Qt::Popup can complete AFTER
            // show() returns (the synchronous refocus in showPopup()
            // then sees the bar still focused and does nothing, and
            // the popup steals keyboard focus a moment later — the
            // bar's text caret disappears). Refocus one turn later
            // so the caret stays visible in the bar.
            QTimer::singleShot(0, this, [this] {
                if (m_searchBar && m_popup && m_popup->isVisible()
                    && !m_searchBar->hasFocus())
                    m_searchBar->setFocus(Qt::OtherFocusReason);
            });
        }
        if (event->type() == QEvent::MouseButtonPress) {
            // A press inside the popup may activate it and move
            // keyboard focus here; give it back to the bar one turn
            // later (unless the press picked an entry, which hides
            // the popup and refocuses the bar itself).
            QTimer::singleShot(0, this, [this] {
                if (m_searchBar && m_popup && m_popup->isVisible()
                    && !m_searchBar->hasFocus())
                    m_searchBar->setFocus(Qt::OtherFocusReason);
            });
        }
        if (event->type() != QEvent::KeyPress)
            return QObject::eventFilter(watched, event);
    }
    // Watched == m_popup with a KeyPress, or watched == m_popupList,
    // falls through to the popup-key handling below; the search bar
    // falls through past it to its own handling.

    if (watched == m_popup || watched == m_popupList
        || watched == m_popupList->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            // Same refocus-after-press as the popup branch above:
            // keep the caret (and typing) in the bar.
            QTimer::singleShot(0, this, [this] {
                if (m_searchBar && m_popup && m_popup->isVisible()
                    && !m_searchBar->hasFocus())
                    m_searchBar->setFocus(Qt::OtherFocusReason);
            });
        }
        if (event->type() != QEvent::KeyPress)
            return QObject::eventFilter(watched, event);
        // Keys that landed on the popup window/list itself (it is
        // shown without activation and its list is NoFocus, so this
        // is a safety net for mouse-activation): navigation is
        // handled here, everything else is forwarded to the search
        // bar so typing can never be swallowed while the dropdown
        // is open.
        const auto *key = static_cast<QKeyEvent *>(event);
        switch (key->key()) {
        case Qt::Key_Down:
            movePopupSelection(1);
            return true;
        case Qt::Key_Up:
            movePopupSelection(-1);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            const QModelIndex current =
                m_popupList ? m_popupList->currentIndex() : QModelIndex();
            if (current.isValid())
                activateRow(current.row());
            else
                hidePopup();
            if (m_searchBar)
                m_searchBar->setFocus(Qt::OtherFocusReason);
            return true;
        }
        case Qt::Key_Escape:
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            hidePopup();
            if (m_searchBar)
                m_searchBar->setFocus(Qt::OtherFocusReason);
            return true;
        default:
            break;
        }
        if (m_searchBar) {
            if (dropdownDebugEnabled())
                qInfo() << "DD popup key forwarded to bar:" << key->text()
                        << "key" << key->key() << "watched"
                        << (watched == m_popup ? "popup" : "list");
            m_searchBar->setFocus(Qt::OtherFocusReason);
            QKeyEvent forwarded(event->type(), key->key(), key->modifiers(), key->text(),
                                key->isAutoRepeat(), key->count());
            QCoreApplication::sendEvent(m_searchBar, &forwarded);
        }
        return true;
    }

    if (watched == m_searchBar && m_searchBar) {
        const QEvent::Type type = event->type();
        if (type == QEvent::FocusIn) {
            if (dropdownDebugEnabled())
                qInfo() << "DD bar FocusIn; textEmpty" << m_searchBar->text().isEmpty()
                        << "popupVisible" << (m_popup && m_popup->isVisible())
                        << "toggleConsumed" << m_togglePressConsumed
                        << "dismissCount" << m_dismissCount;
            m_hasDismissedText = false;
            {
                // Defer so focus handling finishes first. If this
                // FocusIn came from the very press that toggled the
                // popup closed, that press handler set
                // m_togglePressConsumed: skip (and clear) instead of
                // reopening. Any later focus opens immediately —
                // for a non-empty bar showPopup() shows the matching
                // history/remote rows (or schedules the remote fetch
                // when there are no local rows yet).
                const quint64 dismissCount = m_dismissCount;
                QTimer::singleShot(0, this, [this, dismissCount] {
                    if (dropdownDebugEnabled())
                        qInfo() << "DD focus-in deferred; hasFocus"
                                << (m_searchBar && m_searchBar->hasFocus())
                                << "textEmpty" << (m_searchBar && m_searchBar->text().isEmpty())
                                << "toggleConsumed" << m_togglePressConsumed
                                << "dismiss" << dismissCount << "->" << m_dismissCount
                                << "popupVisible" << (m_popup && m_popup->isVisible());
                    if (m_togglePressConsumed) {
                        m_togglePressConsumed = false;
                        return;
                    }
                    if (m_dismissCount != dismissCount)
                        return;
                    if (m_searchBar && m_searchBar->hasFocus()
                        && m_popup && !m_popup->isVisible())
                        showPopup();
                });
            }
        } else if (type == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (dropdownDebugEnabled())
                qInfo() << "DD bar MousePress btn" << mouse->button()
                        << "popupVisible" << (m_popup && m_popup->isVisible())
                        << "dismissedThisTurn" << m_dismissedThisTurn
                        << "barHasFocus" << m_searchBar->hasFocus();
            if (mouse->button() == Qt::LeftButton) {
                if (m_popup && m_popup->isVisible()) {
                    // Clicking the bar while open toggles it closed.
                    // Hide it ourselves (Qt may also auto-hide on this
                    // press, in either order) and consume the FocusIn
                    // this press triggers so the pair can't reopen it.
                    m_togglePressConsumed = true;
                    hidePopup();
                    return QObject::eventFilter(watched, event);
                }
                if (m_dismissedThisTurn) {
                    // This press is the one that just dismissed the
                    // popup (same event-loop turn): toggle-closed,
                    // consume it (and the FocusIn it triggers).
                    m_dismissedThisTurn = false;
                    m_togglePressConsumed = true;
                    return QObject::eventFilter(watched, event);
                }
                // An explicit click is intent to open.
                m_hasDismissedText = false;
                // Also supersedes a toggle-consumed flag left stale
                // by an earlier toggle-close whose FocusIn never
                // arrived (the bar already had focus then).
                m_togglePressConsumed = false;
                const quint64 dismissCount = m_dismissCount;
                QTimer::singleShot(0, this, [this, dismissCount] {
                    if (dropdownDebugEnabled())
                        qInfo() << "DD press deferred; hasFocus"
                                << (m_searchBar && m_searchBar->hasFocus())
                                << "textEmpty" << (m_searchBar && m_searchBar->text().isEmpty())
                                << "dismiss" << dismissCount << "->" << m_dismissCount
                                << "popupVisible" << (m_popup && m_popup->isVisible())
                                << "focusW" << focusWidgetName();
                    if (m_dismissCount != dismissCount)
                        return;
                    if (m_searchBar && m_searchBar->hasFocus()
                        && m_popup && !m_popup->isVisible())
                        showPopup();
                });
            }
        } else if (type == QEvent::FocusOut) {
            QTimer::singleShot(0, this, [this] {
                QWidget *focus = QApplication::focusWidget();
                // Focus inside the dropdown itself (mouse-activated
                // popup) is not "leaving" — the bar keeps ownership
                // of typing via the key forwarding above.
                const bool inPopup = m_popup
                    && (focus == m_popup || (focus && m_popup->isAncestorOf(focus)));
                if (dropdownDebugEnabled())
                    qInfo() << "DD focus-out deferred; focusW" << focusWidgetName()
                            << "inPopup" << inPopup
                            << "popupVisible" << (m_popup && m_popup->isVisible());
                if (inPopup && m_popup && m_popup->isVisible()) {
                    // Focus landed inside the dropdown (popup-window
                    // activation): the bar owns the keyboard, so take
                    // it straight back — this keeps the bar's text
                    // caret visible while the dropdown is open and
                    // routes typing to the bar directly.
                    if (m_searchBar && !m_searchBar->hasFocus())
                        m_searchBar->setFocus(Qt::OtherFocusReason);
                } else if (!inPopup && focus != m_searchBar) {
                    if (m_popup && m_popup->isVisible())
                        hidePopup();
                    m_hasDismissedText = false;
                    // The next FocusIn is a genuine new entry into
                    // the bar, not the tail of a toggle press:
                    // drop any stale toggle-consumed flag.
                    m_togglePressConsumed = false;
                }
            });
        } else if (type == QEvent::Resize || type == QEvent::Move) {
            // A popup anchored to the bar's old geometry would float
            // detached after a window resize/drag; just close it.
            if (m_popup && m_popup->isVisible())
                hidePopup();
        } else if (type == QEvent::KeyPress && m_popup && m_popup->isVisible()) {
            const auto *key = static_cast<QKeyEvent *>(event);
            if (dropdownDebugEnabled())
                qInfo() << "DD bar KeyPress while popup open:" << key->text()
                        << "key" << key->key();
            const int k = key->key();
            if (k == Qt::Key_Down) {
                movePopupSelection(1);
                return true;
            }
            if (k == Qt::Key_Up) {
                movePopupSelection(-1);
                return true;
            }
            if (k == Qt::Key_Return || k == Qt::Key_Enter) {
                const QModelIndex current =
                    m_popupList ? m_popupList->currentIndex() : QModelIndex();
                if (current.isValid()) {
                    activateRow(current.row());
                    return true;
                }
                // Nothing highlighted: close and let Enter submit the
                // typed query instead of activating an entry.
                hidePopup();
            } else if (k == Qt::Key_Escape) {
                hidePopup();
                return true;
            } else if (k == Qt::Key_Tab || k == Qt::Key_Backtab) {
                hidePopup();
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

void CountryChartsManager::movePopupSelection(int delta)
{
    const int count = m_model->rowCount();
    if (count == 0 || !m_popupList)
        return;
    int row = m_popupList->currentIndex().row();
    row = row < 0 ? (delta > 0 ? 0 : count - 1)
                  : qBound(0, row + delta, count - 1);
    const QModelIndex index = m_model->index(row, 0);
    m_popupList->setCurrentIndex(index);
    m_popupList->scrollTo(index);
}

int CountryChartsManager::popupHeight() const
{
    int total = 12;
    for (const SuggestionEntry &entry : m_entries)
        total += entry.subtext.isEmpty() ? 44 : 58;
    // At most roughly six rows visible; the list scrolls beyond that.
    int height = qMin(total, 6 * 58 + 12);

    if (m_searchBar) {
        const QRect barGlobal(m_searchBar->mapToGlobal(QPoint(0, 0)), m_searchBar->size());
        QRect available;
        if (QScreen *screen = QGuiApplication::screenAt(barGlobal.center()))
            available = screen->availableGeometry();
        else if (!QGuiApplication::screens().isEmpty())
            available = QGuiApplication::screens().first()->availableGeometry();
        if (!available.isNull())
            height = qMin(height, qMax(56, available.bottom() - barGlobal.bottom() - 8));
    }
    return qMax(56, height);
}

void CountryChartsManager::applyPopupMask()
{
    if (!m_popup)
        return;
    // Clip to the painted shape (square top, rounded bottom): as a
    // child overlay, the list/scrollbar children paint square
    // corners over the parent's DestinationOut-erased corners,
    // which showed as small black triangles. The mask cuts the
    // whole widget subtree to the rounded outline instead.
    const qreal w = m_popup->width();
    const qreal h = m_popup->height();
    const qreal radius = 16;
    const qreal k = radius * 0.5523;
    QPainterPath maskPath;
    maskPath.moveTo(0, 0);
    maskPath.lineTo(w, 0);
    maskPath.lineTo(w, h - radius);
    maskPath.cubicTo(w, h - radius + k, w - radius + k, h, w - radius, h);
    maskPath.lineTo(radius, h);
    maskPath.cubicTo(radius - k, h, 0, h - radius + k, 0, h - radius);
    maskPath.closeSubpath();
    m_popup->setMask(QRegion(maskPath.toFillPolygon().toPolygon()));
}

void CountryChartsManager::updatePopupGeometry()
{
    if (!m_popup || !m_popup->isVisible() || !m_searchBar)
        return;
    const int height = popupHeight();
    if (height == m_popup->height())
        return;
    m_popup->setFixedSize(m_popup->width(), height);
    applyPopupMask();
}

void CountryChartsManager::showPopup()
{
    if (!m_searchBar || !m_popup || m_popup->isVisible())
        return;
    rebuildPopupEntries();
    const int rows = m_model->rowCount();
    if (dropdownDebugEnabled())
        qInfo() << "DD showPopup rows" << rows << "history" << m_history.size()
                << "barHasFocus" << m_searchBar->hasFocus();
    if (rows == 0) {
        // No local rows (typing with no matching history): kick the
        // remote fetch; its reply re-invokes showPopup() when the
        // suggestions land.
        const QString query = m_searchBar->text().trimmed();
        if (!query.isEmpty())
            scheduleSuggestionFetch(query);
        return;
    }
    // Typing with local rows: fetch remote rows in the background too
    // (no-op when they are already cached for this exact query).
    scheduleSuggestionFetch(m_searchBar->text().trimmed());

    const QRect barGlobal(m_searchBar->mapToGlobal(QPoint(0, 0)), m_searchBar->size());
    m_popup->setFixedSize(barGlobal.width(), popupHeight());
    applyPopupMask();
    // The panel is a child overlay of the bar's window: position it
    // in WINDOW coordinates, flush under the bar.
    QWidget *window = m_searchBar->window();
    if (!window)
        return;
    // Flush against the pill's bottom edge (height(), not +1: a
    // single unpainted row between pill and panel read as a gap).
    const QPoint pos = m_searchBar->mapTo(window, QPoint(0, m_searchBar->height()));

    // Capture what's behind the popup (before it shows) and blur it
    // for the frosted-glass backdrop. The popup sits flush under the
    // bar inside the bar's window, so grab that window (rendered
    // locally) rather than the whole desktop screen — see
    // frostedBlurOf for why the desktop capture stalled the UI.
    auto *popupWindow = static_cast<SearchHistoryPopup *>(m_popup.data());
    QPixmap backdrop;
    {
        const QPixmap shot = window->grab();
        const qreal dpr = window->devicePixelRatioF();
        const QRect localRect(QPoint(qRound(pos.x() * dpr), qRound(pos.y() * dpr)),
                              QSize(qRound(m_popup->width() * dpr),
                                    qRound(m_popup->height() * dpr)));
        if (!shot.isNull() && localRect.intersects(shot.rect()))
            backdrop = frostedBlurOf(shot.copy(localRect.intersected(shot.rect())));
    }
    popupWindow->setBackdrop(backdrop);

    // No initial selection: Enter submits the typed query; Down/Up or
    // the mouse picks an entry.
    if (m_popupList)
        m_popupList->setCurrentIndex(QModelIndex());
    setDropdownOpen(true);

    for (QParallelAnimationGroup *group :
         m_popup->findChildren<QParallelAnimationGroup *>())
        group->stop();

    // Open animation: settle up into the flush position. (No fade:
    // windowOpacity needs a top-level window, and a graphics
    // opacity effect renders black into the translucent corners.)
    m_popup->move(pos + QPoint(0, -6));
    m_popup->show();
    m_popup->raise();
    if (dropdownDebugEnabled())
        qInfo() << "DD after show; barHasFocus"
                << (m_searchBar && m_searchBar->hasFocus())
                << "focusW" << focusWidgetName()
                << "popupVisible" << m_popup->isVisible();

    auto *slide = new QPropertyAnimation(m_popup, "pos", m_popup);
    slide->setDuration(210);
    slide->setStartValue(pos + QPoint(0, -6));
    slide->setEndValue(pos);
    slide->setEasingCurve(Theme::easeOutQuint());
    slide->start(QAbstractAnimation::DeleteWhenStopped);
}

void CountryChartsManager::hidePopup()
{
    if (dropdownDebugEnabled())
        qInfo() << "DD hidePopup called; visible"
                << (m_popup && m_popup->isVisible())
                << "focusW" << focusWidgetName();
    if (m_popup && m_popup->isVisible())
        m_popup->hide();
    setDropdownOpen(false);
}

void CountryChartsManager::activateRow(int row)
{
    if (!m_searchBar || row < 0 || row >= m_entries.size())
        return;
    const SuggestionEntry entry = m_entries.at(row);
    hidePopup();
    if (entry.kind == SuggestionEntry::Kind::Song) {
        // The Hide handler recorded the still-typed query as
        // dismissed, which keeps the popup closed for that text
        // after playback starts. Play the song with every other
        // recommended song as its queue context (Android plays the
        // tapped item's radio from the suggestion list).
        QVector<Track> queue;
        for (const SuggestionEntry &candidate : m_entries) {
            if (candidate.kind == SuggestionEntry::Kind::Song)
                queue.append(candidate.track);
        }
        if (queue.isEmpty())
            queue.append(entry.track);
        emit suggestionTrackSelected(entry.track, queue);
        m_searchBar->setFocus();
        return;
    }
    const QString text = entry.queryText.isEmpty() ? entry.text : entry.queryText;
    if (text.isEmpty())
        return;
    // The Hide handler recorded the old bar text as dismissed;
    // overwrite with the picked text so the resulting textChanged
    // cannot reopen the popup showing the entry just picked.
    m_dismissedText = text;
    m_hasDismissedText = true;
    m_searchBar->setText(text);
    m_searchBar->setFocus();
    m_searchBar->setCursorPosition(text.size());
}

bool CountryChartsManager::dismissedForCurrentText() const
{
    return m_hasDismissedText && m_searchBar
        && m_searchBar->text() == m_dismissedText;
}

bool CountryChartsManager::suggestionsAllowed() const
{
    return m_searchBar && m_searchBar->hasFocus() && !dismissedForCurrentText();
}

void CountryChartsManager::scheduleSuggestionFetch(const QString &query)
{
    if (!m_suggestionDebounce || query.isEmpty() || query == m_remoteQuery)
        return;
    m_suggestionDebounce->start();
}

void CountryChartsManager::retireSuggestionReply()
{
    ++m_suggestionGeneration;
    if (m_suggestionReply) {
        // Disconnect-first supersede (same pattern as refresh()): the
        // aborted reply's finished() must not run our lambda against
        // a reply that has already been deleted.
        m_suggestionReply->disconnect(this);
        m_suggestionReply->abort();
        m_suggestionReply->deleteLater();
        m_suggestionReply = nullptr;
    }
}

void CountryChartsManager::cancelSuggestionFetch()
{
    if (m_suggestionDebounce)
        m_suggestionDebounce->stop();
    retireSuggestionReply();
}

void CountryChartsManager::fetchSuggestions(const QString &query)
{
    if (query.trimmed().isEmpty() || !m_network)
        return;
    retireSuggestionReply();
    const quint64 generation = m_suggestionGeneration;

    // Minimal YouTube Music InnerTube request — the same endpoint and
    // WEB_REMIX client Android's YouTube.searchSuggestions() uses
    // (POST music/get_search_suggestions). Anonymous: no key, cookie,
    // or visitor data is sent or required.
    static const QString kClientVersion = QStringLiteral("1.20260707.12.00");
    const QLocale locale;
    const QStringList localeParts = locale.name().split(QLatin1Char('_'));
    const QString language = localeParts.first();
    const QString country = localeParts.size() > 1 ? localeParts.at(1) : QString();
    QJsonObject client;
    client.insert(QStringLiteral("clientName"), QStringLiteral("WEB_REMIX"));
    client.insert(QStringLiteral("clientVersion"), kClientVersion);
    client.insert(QStringLiteral("gl"), country.isEmpty() ? QStringLiteral("US") : country);
    client.insert(QStringLiteral("hl"), language.isEmpty() ? QStringLiteral("en") : language);
    QJsonObject context;
    context.insert(QStringLiteral("client"), client);
    QJsonObject body;
    body.insert(QStringLiteral("context"), context);
    body.insert(QStringLiteral("input"), query);

    const QUrl url(QStringLiteral(
        "https://music.youtube.com/youtubei/v1/music/get_search_suggestions"
        "?prettyPrint=false"));
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("X-Goog-Api-Format-Version", "1");
    request.setRawHeader("X-YouTube-Client-Name", "67");
    request.setRawHeader("X-YouTube-Client-Version", kClientVersion.toUtf8());
    request.setRawHeader("X-Origin", "https://music.youtube.com");
    request.setRawHeader("Referer", "https://music.youtube.com/");
    request.setHeader(
        QNetworkRequest::UserAgentHeader,
        QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:140.0) "
                       "Gecko/20100101 Firefox/140.0"));
    request.setTransferTimeout(10000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply *reply =
        m_network->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_suggestionReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, query] {
        if (m_suggestionReply == reply)
            m_suggestionReply = nullptr;
        // Snapshot before scheduling deletion (never read a reply
        // after deleteLater()).
        const QNetworkReply::NetworkError networkError = reply->error();
        const QByteArray payload = reply->readAll();
        reply->deleteLater();

        if (generation != m_suggestionGeneration)
            return; // superseded by a newer query while in flight

        QStringList queries;
        QList<SuggestionEntry> items;
        const bool ok = networkError == QNetworkReply::NoError
            && parseSearchSuggestions(payload, &queries, &items);
        // Cache for exactly this query (empty on failure, so the
        // popup degrades to history-only instead of refetch-looping;
        // typing a different query retries).
        m_remoteQuery = query;
        m_remoteQueries = ok ? queries : QStringList{};
        m_remoteItems = ok ? items : QList<SuggestionEntry>{};
        rebuildPopupEntries();
        if (!suggestionsAllowed())
            return;
        if (m_popup && m_popup->isVisible())
            updatePopupGeometry();
        else if (m_model->rowCount() > 0)
            showPopup();
    });
}

namespace {

// Joined text of a {runs:[{text},...]} object ("" when absent).
QString runsText(const QJsonObject &textObject)
{
    const QJsonArray runs = textObject.value(QStringLiteral("runs")).toArray();
    QString text;
    for (const QJsonValue &runValue : runs)
        text += runValue.toObject().value(QStringLiteral("text")).toString();
    return text;
}

// Text of flexColumns[column] ("" when the column/run is absent).
QString flexColumnText(const QJsonObject &renderer, int column)
{
    const QJsonArray columns = renderer.value(QStringLiteral("flexColumns")).toArray();
    if (column < 0 || column >= columns.size())
        return {};
    const QJsonObject flex = columns.at(column).toObject()
        .value(QStringLiteral("musicResponsiveListItemFlexColumnRenderer")).toObject();
    return runsText(flex.value(QStringLiteral("text")).toObject());
}

// First run of flexColumns[column] plus its browse id ("" when absent).
QString flexColumnFirstRun(const QJsonObject &renderer, int column, QString *browseId)
{
    if (browseId)
        browseId->clear();
    const QJsonArray columns = renderer.value(QStringLiteral("flexColumns")).toArray();
    if (column < 0 || column >= columns.size())
        return {};
    const QJsonObject flex = columns.at(column).toObject()
        .value(QStringLiteral("musicResponsiveListItemFlexColumnRenderer")).toObject();
    const QJsonArray runs = flex.value(QStringLiteral("text")).toObject()
        .value(QStringLiteral("runs")).toArray();
    if (runs.isEmpty())
        return {};
    const QJsonObject run = runs.first().toObject();
    if (browseId) {
        *browseId = run.value(QStringLiteral("navigationEndpoint")).toObject()
            .value(QStringLiteral("browseEndpoint")).toObject()
            .value(QStringLiteral("browseId")).toString();
    }
    return run.value(QStringLiteral("text")).toString();
}

// Largest thumbnail URL of thumbnail.musicThumbnailRenderer.thumbnail
// ("" when absent).
QString bestThumbnailUrl(const QJsonObject &renderer)
{
    const QJsonArray thumbnails =
        renderer.value(QStringLiteral("thumbnail")).toObject()
            .value(QStringLiteral("musicThumbnailRenderer")).toObject()
            .value(QStringLiteral("thumbnail")).toObject()
            .value(QStringLiteral("thumbnails")).toArray();
    QString best;
    int bestWidth = -1;
    for (const QJsonValue &value : thumbnails) {
        const QJsonObject thumb = value.toObject();
        const int width = thumb.value(QStringLiteral("width")).toInt();
        if (width >= bestWidth) {
            bestWidth = width;
            best = thumb.value(QStringLiteral("url")).toString();
        }
    }
    return best;
}

// Splits a "Song • Artist • 208M plays" style secondary line into
// cleaned segments (whitespace trimmed, empties dropped).
QStringList bulletSegments(const QString &text)
{
    QStringList segments;
    for (const QString &part : text.split(QChar(0x2022))) {
        const QString segment = part.trimmed();
        if (!segment.isEmpty())
            segments.append(segment);
    }
    return segments;
}

// Drops a leading type segment ("Song", "Album", ...) and trailing
// stats segments ("208M plays", a bare year) from a secondary line,
// returning the remaining middle segments (the artists).
QStringList middleSegments(QStringList segments)
{
    static const QStringList kTypes = {
        QStringLiteral("Song"), QStringLiteral("Video"), QStringLiteral("Episode"),
        QStringLiteral("Album"), QStringLiteral("Artist"), QStringLiteral("Playlist"),
        QStringLiteral("Podcast"),
    };
    if (!segments.isEmpty() && kTypes.contains(segments.first(), Qt::CaseInsensitive))
        segments.removeFirst();
    while (!segments.isEmpty()) {
        const QString last = segments.last();
        bool isYear = false;
        last.toInt(&isYear);
        if (isYear || last.endsWith(QStringLiteral("plays"), Qt::CaseInsensitive)
            || last.endsWith(QStringLiteral("views"), Qt::CaseInsensitive)
            || last.endsWith(QStringLiteral("monthly audience"), Qt::CaseInsensitive))
            segments.removeLast();
        else
            break;
    }
    return segments;
}

} // namespace

bool CountryChartsManager::parseSearchSuggestions(const QByteArray &payload,
                                                   QStringList *queries,
                                                   QList<SuggestionEntry> *items)
{
    if (queries)
        queries->clear();
    if (items)
        items->clear();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return false;

    const QJsonArray sections = document.object()
        .value(QStringLiteral("contents")).toArray();
    for (const QJsonValue &sectionValue : sections) {
        const QJsonArray rows = sectionValue.toObject()
            .value(QStringLiteral("searchSuggestionsSectionRenderer")).toObject()
            .value(QStringLiteral("contents")).toArray();
        for (const QJsonValue &rowValue : rows) {
            const QJsonObject row = rowValue.toObject();
            if (const QJsonObject suggestion =
                    row.value(QStringLiteral("searchSuggestionRenderer")).toObject();
                !suggestion.isEmpty()) {
                if (queries) {
                    const QString query = runsText(
                        suggestion.value(QStringLiteral("suggestion")).toObject());
                    if (!query.isEmpty())
                        queries->append(query);
                }
                continue;
            }
            const QJsonObject renderer =
                row.value(QStringLiteral("musicResponsiveListItemRenderer")).toObject();
            if (renderer.isEmpty() || !items)
                continue;

            const QJsonObject navigation =
                renderer.value(QStringLiteral("navigationEndpoint")).toObject();
            const QString pageType = navigation
                .value(QStringLiteral("browseEndpoint")).toObject()
                .value(QStringLiteral("browseEndpointContextSupportedConfigs")).toObject()
                .value(QStringLiteral("browseEndpointContextMusicConfig")).toObject()
                .value(QStringLiteral("pageType")).toString();
            const QString browseId = navigation
                .value(QStringLiteral("browseEndpoint")).toObject()
                .value(QStringLiteral("browseId")).toString();
            const bool isWatch = navigation.contains(QStringLiteral("watchEndpoint"))
                || navigation.contains(QStringLiteral("watchPlaylistEndpoint"));
            const QString title = flexColumnText(renderer, 0);
            const QString thumbnail = bestThumbnailUrl(renderer);
            if (title.isEmpty() || thumbnail.isEmpty() || browseId.isEmpty() && !isWatch)
                continue;

            if (pageType == QLatin1String("MUSIC_PAGE_TYPE_ARTIST")
                || pageType == QLatin1String("MUSIC_PAGE_TYPE_LIBRARY_ARTIST")) {
                SuggestionEntry entry;
                entry.kind = SuggestionEntry::Kind::Artist;
                entry.text = title;
                entry.subtext = flexColumnText(renderer, 1);
                entry.queryText = title;
                items->append(entry);
                continue;
            }
            if (pageType == QLatin1String("MUSIC_PAGE_TYPE_ALBUM")
                || pageType == QLatin1String("MUSIC_PAGE_TYPE_AUDIOBOOK")) {
                QStringList segments = bulletSegments(flexColumnText(renderer, 1));
                QString year;
                if (!segments.isEmpty()) {
                    bool isYear = false;
                    segments.last().toInt(&isYear);
                    if (isYear)
                        year = segments.takeLast();
                }
                const QStringList artists = middleSegments(segments);
                SuggestionEntry entry;
                entry.kind = SuggestionEntry::Kind::Album;
                entry.text = title;
                entry.subtext = artists.join(QStringLiteral(" • "));
                if (!year.isEmpty())
                    entry.subtext = entry.subtext.isEmpty()
                        ? year
                        : entry.subtext + QStringLiteral(" • ") + year;
                if (entry.subtext.isEmpty())
                    entry.subtext = QStringLiteral("Album");
                entry.queryText = artists.isEmpty()
                    ? title
                    : artists.join(QStringLiteral(" ")) + QStringLiteral(" ") + title;
                items->append(entry);
                continue;
            }
            if (!isWatch && !navigation.isEmpty())
                continue; // playlist/podcast/other browse row: dropped, as on Android

            // Song (Android SearchSuggestionPage.isSong): a video id is
            // mandatory, mirroring its SongItem construction guards.
            const QString videoId = renderer.value(QStringLiteral("playlistItemData"))
                .toObject().value(QStringLiteral("videoId")).toString();
            if (videoId.isEmpty())
                continue;
            QString albumId;
            const QString album = flexColumnFirstRun(renderer, 2, &albumId);
            const QStringList artists =
                middleSegments(bulletSegments(flexColumnText(renderer, 1)));
            bool explicitFlag = false;
            for (const QJsonValue &badgeValue :
                 renderer.value(QStringLiteral("badges")).toArray()) {
                if (badgeValue.toObject()
                        .value(QStringLiteral("musicInlineBadgeRenderer")).toObject()
                        .value(QStringLiteral("icon")).toObject()
                        .value(QStringLiteral("iconType")).toString()
                    == QLatin1String("MUSIC_EXPLICIT_BADGE"))
                    explicitFlag = true;
            }
            Track track;
            track.id = videoId;
            track.title = title;
            track.artist = artists.join(QStringLiteral(", "));
            track.album = album;
            track.albumId = albumId;
            track.artworkUrl = thumbnail;
            track.explicitFlag = explicitFlag;

            SuggestionEntry entry;
            entry.kind = SuggestionEntry::Kind::Song;
            entry.text = title;
            entry.subtext = track.artist;
            if (!album.isEmpty())
                entry.subtext = entry.subtext.isEmpty()
                    ? album
                    : entry.subtext + QStringLiteral(" • ") + album;
            entry.track = track;
            items->append(entry);
        }
    }
    return true;
}

void CountryChartsManager::refresh()
{
    if (m_reply) {
        // Disconnect first so the aborted reply's finished() cannot run
        // our lambda later against a reply that has already been deleted.
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    // Free iTunes Top Songs RSS feed (no API key):
    //   https://itunes.apple.com/{storefront}/rss/topsongs/limit=50/json
    const QString code = storefrontCodeForCountry(m_country);
    const QUrl url(QStringLiteral("https://itunes.apple.com/%1/rss/topsongs/limit=50/json")
                       .arg(code));

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodify/1.0"));
    request.setTransferTimeout(12000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply *reply = m_network->get(request);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (m_reply == reply)
            m_reply = nullptr;
        parseReply(reply);
    });
}

void CountryChartsManager::parseReply(QNetworkReply *reply)
{
    // Snapshot everything off the reply BEFORE scheduling its
    // deletion (never read a reply after deleteLater()).
    const QNetworkReply::NetworkError networkError = reply->error();
    const QString errorString = reply->errorString();
    const int httpStatus =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray payload = reply->readAll();
    reply->deleteLater();

    if (networkError == QNetworkReply::OperationCanceledError)
        return; // superseded by a newer refresh(); not an error
    if (networkError != QNetworkReply::NoError) {
        qWarning() << "CountryChartsManager: iTunes chart request failed:"
                   << errorString;
        return;
    }

    if (httpStatus < 200 || httpStatus >= 300) {
        qWarning() << "CountryChartsManager: iTunes returned HTTP" << httpStatus;
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        qWarning() << "CountryChartsManager: could not parse iTunes chart JSON:"
                   << parseError.errorString();
        return;
    }

    // iTunes RSS JSON shape: { "feed": { "entry": [ {...}, ... ] } } in
    // chart order (rank = position + 1). Each entry carries
    // "im:name" -> { "label": title } and "im:artist" -> { "label": artist }.
    const QJsonArray entries =
        document.object()
            .value(QStringLiteral("feed"))
            .toObject()
            .value(QStringLiteral("entry"))
            .toArray();

    QList<ChartTrack> tracks;
    tracks.reserve(entries.size());

    for (int i = 0; i < entries.size(); ++i) {
        const QJsonObject entry = entries.at(i).toObject();
        const QString title = entry.value(QStringLiteral("im:name"))
                                  .toObject()
                                  .value(QStringLiteral("label"))
                                  .toString()
                                  .trimmed();
        if (title.isEmpty())
            continue;

        ChartTrack track;
        track.rank = i + 1;
        track.title = title;
        track.artist = entry.value(QStringLiteral("im:artist"))
                             .toObject()
                             .value(QStringLiteral("label"))
                             .toString()
                             .trimmed();

        // Largest available entry image becomes the dropdown cover art.
        const QJsonArray images =
            entry.value(QStringLiteral("im:image")).toArray();
        int bestHeight = -1;
        for (const QJsonValue &imageValue : images) {
            const QJsonObject image = imageValue.toObject();
            const int height = image.value(QStringLiteral("attributes"))
                                   .toObject()
                                   .value(QStringLiteral("height"))
                                   .toString()
                                   .toInt();
            if (height >= bestHeight) {
                bestHeight = height;
                track.artworkUrl =
                    image.value(QStringLiteral("label")).toString().trimmed();
            }
        }

        tracks.append(track);
    }

    m_tracks = tracks;
    rebuildModel();
    qInfo() << "CountryChartsManager: loaded" << tracks.size()
            << "iTunes chart tracks for" << m_country;
    emit chartsUpdated(m_tracks);
}

void CountryChartsManager::rebuildModel()
{
    rebuildPopupEntries();
}

void CountryChartsManager::rebuildPopupEntries()
{
    // Row order mirrors Android's OnlineSearchScreen sections:
    // matching history first (all history when the bar is empty — the
    // state the popup originally opened in — otherwise at most three
    // matches, Android's MaxMatchingHistory), then the remote text
    // suggestions for the exact current query (deduped, excluding the
    // query itself and anything already in history), then the
    // recommended songs/artists/albums for that query (songs deduped
    // by video id). Remote rows only merge while m_remoteQuery still
    // matches the bar text; a newer query's pending fetch simply has
    // no remote rows until it lands.
    const QString prefix = m_searchBar ? m_searchBar->text().trimmed() : QString();
    QList<SuggestionEntry> entries;
    const auto historyEntry = [](const QString &history) {
        SuggestionEntry entry;
        entry.kind = SuggestionEntry::Kind::History;
        entry.text = history;
        entry.queryText = history;
        return entry;
    };
    if (prefix.isEmpty()) {
        entries.reserve(m_history.size());
        for (const QString &history : m_history)
            entries.append(historyEntry(history));
    } else {
        int matching = 0;
        for (const QString &history : m_history) {
            if (matching >= 3)
                break;
            if (history.contains(prefix, Qt::CaseInsensitive)) {
                entries.append(historyEntry(history));
                ++matching;
            }
        }
        if (m_remoteQuery == prefix) {
            const auto inHistory = [this](const QString &query) {
                for (const QString &history : m_history) {
                    if (history.compare(query, Qt::CaseInsensitive) == 0)
                        return true;
                }
                return false;
            };
            QStringList seenQueries;
            for (const QString &query : m_remoteQueries) {
                const QString key = query.toLower();
                if (query.compare(prefix, Qt::CaseInsensitive) == 0
                    || inHistory(query) || seenQueries.contains(key))
                    continue;
                seenQueries.append(key);
                SuggestionEntry entry;
                entry.kind = SuggestionEntry::Kind::Query;
                entry.text = query;
                entry.queryText = query;
                entries.append(entry);
            }
            QStringList seenSongIds;
            for (const SuggestionEntry &item : m_remoteItems) {
                if (item.kind == SuggestionEntry::Kind::Song) {
                    if (seenSongIds.contains(item.track.id))
                        continue;
                    seenSongIds.append(item.track.id);
                }
                entries.append(item);
            }
        }
    }

    m_entries = entries;
    // m_model is always a SearchPopupModel (see the constructor); it
    // has no Q_OBJECT of its own, so no qobject_cast is available.
    static_cast<SearchPopupModel *>(m_model)->setEntries(m_entries);
    // Rows may have changed under an already-open popup (typing,
    // remote reply, history update): keep its height in sync.
    updatePopupGeometry();
}

QString CountryChartsManager::formatTrack(const ChartTrack &track)
{
    // e.g. "#1  Song Title - Artist Name" ("#1  Song Title" without artist)
    QString text = QStringLiteral("#%1  ").arg(track.rank) + track.title;
    if (!track.artist.isEmpty())
        text += QStringLiteral(" - ") + track.artist;
    return text;
}

} // namespace moodify
