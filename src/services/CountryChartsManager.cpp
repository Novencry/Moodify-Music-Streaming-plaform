#include "CountryChartsManager.h"

#include "Theme.h"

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
// reads as real translucent frosted glass over the live UI. (Same
// technique as the sidebar's create popover.)
QPixmap frostedCaptureOf(const QRect &globalRect)
{
    QScreen *screen = QGuiApplication::screenAt(globalRect.center());
    if (!screen || globalRect.isEmpty())
        return {};
    const qreal dpr = screen->devicePixelRatio();
    const QPixmap shot = screen->grabWindow(
        0, int(globalRect.x() * dpr), int(globalRect.y() * dpr),
        int(globalRect.width() * dpr), int(globalRect.height() * dpr));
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

        const QRect tile(option.rect.x() + 16, option.rect.center().y() - 14, 28, 28);
        const QPixmap icon = Theme::iconPixmap(QStringLiteral("search"), mutedInk, 16);
        painter->drawPixmap(tile.center() - QPoint(icon.width() / 2, icon.height() / 2),
                            icon);

        const int tx = tile.right() + 12;
        const int avail = qMax(10, option.rect.right() - tx - 14);
        const QFont titleFont = Theme::font(13, QFont::DemiBold);
        const QString shownTitle =
            QFontMetrics(titleFont).elidedText(text, Qt::ElideRight, avail);
        painter->setFont(titleFont);
        painter->setPen(ink);
        painter->drawText(QRect(tx, option.rect.y(), avail, option.rect.height()),
                          Qt::AlignVCenter | Qt::AlignLeft, shownTitle);

        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override
    {
        Q_UNUSED(option);
        Q_UNUSED(index);
        return QSize(420, 44);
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
        // NoDropShadowWindowHint: the native DWM shadow paints black
        // into the transparent corners outside the rounded shape.
        setWindowFlags(Qt::Popup | Qt::FramelessWindowHint
                       | Qt::NoDropShadowWindowHint);
        setAttribute(Qt::WA_TranslucentBackground);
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
        m_list->setAttribute(Qt::WA_TranslucentBackground);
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
        m_list->setUniformItemSizes(true);
        m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setSelectionMode(QAbstractItemView::SingleSelection);
        m_list->setMouseTracking(true);
        m_list->viewport()->setMouseTracking(true);
        m_list->setItemDelegate(new SearchSuggestionDelegate(m_list));
        layout->addWidget(m_list);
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
                const qreal radius = 16;
                QPainterPath path;
                path.moveTo(rr.left(), rr.top());
                path.lineTo(rr.right(), rr.top());
                path.lineTo(rr.right(), rr.bottom() - radius);
                // Quarter-circles via cubics (kappa ≈ 0.5523): arcTo's
                // sweep direction here threw the corners into spikes
                // below the bottom edge instead of rounding them.
                const qreal k = radius * 0.5523;
                path.cubicTo(rr.right(), rr.bottom() - radius + k,
                             rr.right() - radius + k, rr.bottom(),
                             rr.right() - radius, rr.bottom());
                path.lineTo(rr.left() + radius, rr.bottom());
                path.cubicTo(rr.left() + radius - k, rr.bottom(),
                             rr.left(), rr.bottom() - radius + k,
                             rr.left(), rr.bottom() - radius);
                path.closeSubpath();

                // Strong tint over the blurred capture: at panel-like
                // alphas (~110) high-contrast cards behind the popup
                // would shine straight through. These stops match the
                // seam colors in Theme's GlobalSearch QSS.
                QColor topTint;
                QColor bottomTint;
                if (Theme::darkMode()) {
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

                // Accent outline on sides/bottom; the top edge is the
                // seam with the bar, so it is repainted in the seam
                // color instead of accent.
                painter.setPen(QPen(Theme::accent(), 1));
                painter.drawPath(path);
                painter.setPen(QPen(topTint, 1));
                painter.drawLine(rr.topLeft(), rr.topRight());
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
    , m_model(new QStringListModel(this))
    , m_popup(new SearchHistoryPopup)
{
    m_popupList = static_cast<SearchHistoryPopup *>(m_popup)->list();
    m_popupList->setModel(m_model);
    m_popup->installEventFilter(this);
    connect(m_popupList, &QListView::clicked, this, [this](const QModelIndex &index) {
        activateEntry(index.data(Qt::DisplayRole).toString());
    });
}

CountryChartsManager::~CountryChartsManager()
{
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
    }
    delete m_popup;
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
    m_searchBar->installEventFilter(this);
    // Typing closes the popup (results take over); clearing the text
    // does not reopen it on its own — a click or fresh focus does.
    connect(m_searchBar, &QLineEdit::textChanged, this,
            [this](const QString &text) {
                rebuildPopupEntries();
                if (!text.trimmed().isEmpty())
                    hidePopup();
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
    if (watched == m_popup) {
        if (event->type() == QEvent::Hide) {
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
            setDropdownOpen(true);
        }
        return QObject::eventFilter(watched, event);
    }

    if (watched == m_searchBar && m_searchBar) {
        const QEvent::Type type = event->type();
        if (type == QEvent::FocusIn) {
            m_hasDismissedText = false;
            if (m_searchBar->text().isEmpty()) {
                // Defer so focus handling finishes first. If this
                // FocusIn came from the very press that toggled the
                // popup closed, that press handler set
                // m_togglePressConsumed: skip (and clear) instead of
                // reopening. Any later focus opens immediately.
                const quint64 dismissCount = m_dismissCount;
                QTimer::singleShot(0, this, [this, dismissCount] {
                    if (m_togglePressConsumed) {
                        m_togglePressConsumed = false;
                        return;
                    }
                    if (m_dismissCount != dismissCount)
                        return;
                    if (m_searchBar && m_searchBar->hasFocus()
                        && m_searchBar->text().isEmpty() && m_popup
                        && !m_popup->isVisible())
                        showPopup();
                });
            }
        } else if (type == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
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
                const quint64 dismissCount = m_dismissCount;
                QTimer::singleShot(0, this, [this, dismissCount] {
                    if (m_dismissCount != dismissCount)
                        return;
                    if (m_searchBar && m_searchBar->hasFocus()
                        && m_searchBar->text().isEmpty() && m_popup
                        && !m_popup->isVisible())
                        showPopup();
                });
            }
        } else if (type == QEvent::FocusOut) {
            QTimer::singleShot(0, this, [this] {
                if (QApplication::focusWidget() != m_searchBar) {
                    if (m_popup && m_popup->isVisible())
                        hidePopup();
                    m_hasDismissedText = false;
                }
            });
        } else if (type == QEvent::Resize || type == QEvent::Move) {
            // A popup anchored to the bar's old geometry would float
            // detached after a window resize/drag; just close it.
            if (m_popup && m_popup->isVisible())
                hidePopup();
        } else if (type == QEvent::KeyPress && m_popup && m_popup->isVisible()) {
            const auto *key = static_cast<QKeyEvent *>(event);
            const int k = key->key();
            const auto moveSelection = [this](int delta) {
                const int count = m_model->rowCount();
                if (count == 0 || !m_popupList)
                    return;
                int row = m_popupList->currentIndex().row();
                row = row < 0 ? (delta > 0 ? 0 : count - 1)
                              : qBound(0, row + delta, count - 1);
                const QModelIndex index = m_model->index(row, 0);
                m_popupList->setCurrentIndex(index);
                m_popupList->scrollTo(index);
            };
            if (k == Qt::Key_Down) {
                moveSelection(1);
                return true;
            }
            if (k == Qt::Key_Up) {
                moveSelection(-1);
                return true;
            }
            if (k == Qt::Key_Return || k == Qt::Key_Enter) {
                const QModelIndex current =
                    m_popupList ? m_popupList->currentIndex() : QModelIndex();
                if (current.isValid()) {
                    activateEntry(current.data(Qt::DisplayRole).toString());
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

void CountryChartsManager::showPopup()
{
    if (!m_searchBar || !m_popup || m_popup->isVisible())
        return;
    rebuildPopupEntries();
    const int rows = m_model->rowCount();
    if (rows == 0)
        return;

    const QRect barGlobal(m_searchBar->mapToGlobal(QPoint(0, 0)), m_searchBar->size());

    QRect available;
    if (QScreen *screen = QGuiApplication::screenAt(barGlobal.center()))
        available = screen->availableGeometry();
    else if (!QGuiApplication::screens().isEmpty())
        available = QGuiApplication::screens().first()->availableGeometry();
    int maxHeight = qMin(rows, 6) * 44 + 16;
    if (!available.isNull())
        maxHeight = qMin(maxHeight, qMax(56, available.bottom() - barGlobal.bottom() - 8));
    const int height = qMax(56, maxHeight);

    m_popup->setFixedSize(barGlobal.width(), height);
    const QPoint pos(barGlobal.left(), barGlobal.bottom() + 1);

    // Capture what's behind the popup (before it shows) and blur it
    // for the frosted-glass backdrop.
    auto *popupWindow = static_cast<SearchHistoryPopup *>(m_popup);
    popupWindow->setBackdrop(frostedCaptureOf(QRect(pos, m_popup->size())));

    // No initial selection: Enter submits the typed query; Down/Up or
    // the mouse picks an entry.
    if (m_popupList)
        m_popupList->setCurrentIndex(QModelIndex());
    setDropdownOpen(true);

    for (QParallelAnimationGroup *group :
         m_popup->findChildren<QParallelAnimationGroup *>())
        group->stop();

    // Open animation: fade + settle up into the flush position, using
    // windowOpacity (a graphics effect on a translucent popup renders
    // black outside the painted shape, and would only run once anyway).
    m_popup->move(pos + QPoint(0, -6));
    m_popup->setWindowOpacity(0.0);
    m_popup->show();
    m_popup->raise();

    auto *fade = new QPropertyAnimation(m_popup, "windowOpacity", m_popup);
    fade->setDuration(210);
    fade->setStartValue(0.0);
    fade->setEndValue(1.0);
    fade->setEasingCurve(Theme::easeOutQuint());
    auto *slide = new QPropertyAnimation(m_popup, "pos", m_popup);
    slide->setDuration(210);
    slide->setStartValue(pos + QPoint(0, -6));
    slide->setEndValue(pos);
    slide->setEasingCurve(Theme::easeOutQuint());
    auto *group = new QParallelAnimationGroup(m_popup);
    group->addAnimation(fade);
    group->addAnimation(slide);
    connect(group, &QParallelAnimationGroup::finished, this, [this] {
        if (m_popup)
            m_popup->setWindowOpacity(1.0);
    });
    group->start(QAbstractAnimation::DeleteWhenStopped);
}

void CountryChartsManager::hidePopup()
{
    if (m_popup && m_popup->isVisible())
        m_popup->hide();
    setDropdownOpen(false);
}

void CountryChartsManager::activateEntry(const QString &text)
{
    if (text.isEmpty() || !m_searchBar)
        return;
    hidePopup();
    // The Hide handler recorded the old bar text as dismissed;
    // overwrite with the picked text so the resulting textChanged
    // cannot reopen the popup showing the entry just picked.
    m_dismissedText = text;
    m_hasDismissedText = true;
    m_searchBar->setText(text);
    m_searchBar->setFocus();
    m_searchBar->setCursorPosition(text.size());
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
    reply->deleteLater();

    if (reply->error() == QNetworkReply::OperationCanceledError)
        return; // superseded by a newer refresh(); not an error
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "CountryChartsManager: iTunes chart request failed:"
                   << reply->errorString();
        return;
    }

    const int httpStatus =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus < 200 || httpStatus >= 300) {
        qWarning() << "CountryChartsManager: iTunes returned HTTP" << httpStatus;
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(reply->readAll(), &parseError);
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
    // History entries containing the current bar text (all of them when
    // the bar is empty, the only state the popup opens in). Order is
    // most-recent-first, as stored.
    const QString prefix = m_searchBar ? m_searchBar->text().trimmed() : QString();
    QStringList entries;
    entries.reserve(m_history.size());
    for (const QString &entry : m_history) {
        if (prefix.isEmpty() || entry.contains(prefix, Qt::CaseInsensitive))
            entries.append(entry);
    }
    if (m_model->stringList() != entries)
        m_model->setStringList(entries);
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
