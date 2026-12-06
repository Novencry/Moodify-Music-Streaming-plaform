#include "CountryChartsManager.h"

#include "ArtworkCache.h"
#include "Theme.h"

#include <QCompleter>
#include <QDateTime>
#include <QEvent>
#include <QFontMetrics>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include <QStyle>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLineEdit>
#include <QListView>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QStringListModel>
#include <QTimer>
#include <QUrl>

namespace moodify {
namespace {

// The popup panel itself is a plain QListView styled by
// QListView#SearchCompleterPopup in Theme.cpp (matching QMenu: near-white
// fill, soft border, 12px radius, padding). Custom translucent painting
// on the top-level popup proved unreliable (no paint engine on first
// show), so backgrounds are left to the stylesheet and this delegate
// paints the rows.

// App-like suggestion rows: 28px rounded cover/icon tile, accent rank,
// semibold title + muted artist, soft hover and accent-tint selection.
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
                painter->fillPath(path, QColor(0, 0, 0, 14));
            }
        }

        const bool isChart = text.startsWith(QLatin1Char('#'));
        QString rankText;
        QString title = text;
        QString artist;
        if (isChart) {
            const int sep = text.indexOf(QStringLiteral("  "));
            if (sep > 0) {
                rankText = text.left(sep);
                const QString rest = text.mid(sep + 2);
                const int dash = rest.indexOf(QStringLiteral(" - "));
                if (dash >= 0) {
                    title = rest.left(dash);
                    artist = rest.mid(dash + 3);
                } else {
                    title = rest;
                }
            }
        }

        const QRect tile(option.rect.x() + 16, option.rect.center().y() - 14, 28, 28);
        if (isChart) {
            const QString artKey = QStringLiteral("chart:") + text;
            QPixmap pix = ArtworkCache::instance()->artworkFor(artKey, 56);
            if (pix.isNull()) {
                ArtworkCache::instance()->ensureArtwork(artKey);
                pix = Theme::cover(text, Theme::accent().darker(140),
                                   Theme::accent().lighter(130), 56);
            }
            QPainterPath clip;
            clip.addRoundedRect(tile, 6, 6);
            painter->save();
            painter->setClipPath(clip);
            painter->drawPixmap(tile, pix);
            painter->restore();
        } else {
            const QPixmap icon =
                Theme::iconPixmap(QStringLiteral("search"), Theme::muted(), 16);
            painter->drawPixmap(tile.center() - QPoint(icon.width() / 2, icon.height() / 2),
                                icon);
        }

        int tx = tile.right() + 12;
        const int avail = qMax(10, option.rect.right() - tx - 14);

        if (isChart && !rankText.isEmpty()) {
            painter->setFont(Theme::font(13, QFont::DemiBold));
            painter->setPen(Theme::accent().darker(115));
            painter->drawText(QRect(tx, option.rect.y(), 38, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft, rankText);
            tx += 40;
        }

        const QFont titleFont = Theme::font(13, QFont::DemiBold);
        const QFont artistFont = Theme::font(13);
        const QString artistSuffix =
            isChart && !artist.isEmpty() ? QStringLiteral(" - ") + artist : QString();
        const int artistWidth = artistSuffix.isEmpty()
            ? 0
            : QFontMetrics(artistFont).horizontalAdvance(artistSuffix);
        const QString shownTitle =
            QFontMetrics(titleFont).elidedText(title, Qt::ElideRight,
                                               qMax(10, avail - artistWidth));
        painter->setFont(titleFont);
        painter->setPen(QColor(QStringLiteral("#1B1B1B")));
        const QRect titleRect(tx, option.rect.y(),
                              QFontMetrics(titleFont).horizontalAdvance(shownTitle),
                              option.rect.height());
        painter->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, shownTitle);

        if (!artistSuffix.isEmpty() && artistWidth <= avail) {
            painter->setFont(artistFont);
            painter->setPen(Theme::muted());
            painter->drawText(
                QRect(titleRect.right(), option.rect.y(), artistWidth,
                      option.rect.height()),
                Qt::AlignVCenter | Qt::AlignLeft, artistSuffix);
        }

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

} // namespace

CountryChartsManager::CountryChartsManager(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
    , m_model(new QStringListModel(this))
    , m_completer(new QCompleter(this))
{
    m_completer->setModel(m_model);
    m_completer->setCompletionMode(QCompleter::PopupCompletion);
    m_completer->setFilterMode(Qt::MatchContains);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_completer->setWrapAround(false);
    m_completer->setMaxVisibleItems(12);

    // App-matching popup: rounded frosted panel with cover-art rows.
    auto *popup = new QListView;
    popup->setObjectName(QStringLiteral("SearchCompleterPopup"));
    popup->setFrameShape(QFrame::NoFrame);
    popup->setUniformItemSizes(true);
    popup->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    popup->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    popup->setSelectionMode(QAbstractItemView::SingleSelection);
    popup->setMouseTracking(true);
    popup->viewport()->setMouseTracking(true);
    // setPopup() first: QCompleter installs its own highlighting delegate
    // on the popup it is given, so ours must be set afterwards to stick.
    m_completer->setPopup(popup);
    popup->setItemDelegate(new SearchSuggestionDelegate(popup));
    popup->installEventFilter(this);
    connect(ArtworkCache::instance(), &ArtworkCache::artworkReady, this,
            [this, popup](const QString &key) {
                if (key.startsWith(QStringLiteral("chart:")) && popup->isVisible())
                    popup->viewport()->update();
            });

    // Fade-in animation for the popup (started on Show in eventFilter).
    m_popupFade = new QGraphicsOpacityEffect(popup);
    m_popupFade->setOpacity(1.0);
    popup->setGraphicsEffect(m_popupFade);
    m_popupFadeAnim = new QPropertyAnimation(m_popupFade, "opacity", this);
    m_popupFadeAnim->setDuration(180);
    m_popupFadeAnim->setStartValue(0.0);
    m_popupFadeAnim->setEndValue(1.0);
    m_popupFadeAnim->setEasingCurve(QEasingCurve::OutCubic);

    connect(m_completer, QOverload<const QString &>::of(&QCompleter::activated), this,
            &CountryChartsManager::onCompleterActivated);
}

CountryChartsManager::~CountryChartsManager()
{
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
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
    // Defer: this can be reached from the completer's activated() handler
    // (via trackSelected -> MainWindow -> SearchPage -> historyChanged),
    // while the popup is still being torn down.
    QTimer::singleShot(0, this, [this] { rebuildModel(); });
}

void CountryChartsManager::attachToSearchBar(QLineEdit *searchBar)
{
    if (!searchBar)
        return;
    if (m_searchBar && m_searchBar != searchBar)
        m_searchBar->removeEventFilter(this);
    m_searchBar = searchBar;
    m_searchBar->setCompleter(m_completer);
    m_searchBar->installEventFilter(this);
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
    if (watched == m_completer->popup()) {
        if (event->type() == QEvent::Hide) {
            m_lastPopupDismissedMs = QDateTime::currentMSecsSinceEpoch();
            setDropdownOpen(false);
        } else if (event->type() == QEvent::Show) {
            setDropdownOpen(true);
            if (m_popupFade && m_popupFadeAnim && m_popupFade->opacity() < 0.9) {
                m_popupFadeAnim->stop();
                m_popupFade->setOpacity(0.0);
                m_popupFadeAnim->start();
            }
        }
        return QObject::eventFilter(watched, event);
    }

    if (watched == m_searchBar && m_searchBar
        && (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress)
        && m_searchBar->text().trimmed().isEmpty()) {
        // Show search history + the full Top 50 immediately; defer so
        // focus/click handling in the line edit finishes first. The
        // cooldown check at fire time is essential: closing the popup
        // (Esc, selection, clicking back into the bar) returns focus to
        // the line edit, and without it this handler would instantly
        // reopen the dropdown so it could never be dismissed.
        QTimer::singleShot(0, this, [this] {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if (m_searchBar && m_searchBar->text().trimmed().isEmpty()
                && !m_completer->popup()->isVisible()
                && m_completer->model()->rowCount() > 0
                && nowMs - m_lastPopupDismissedMs > 700) {
                // Flush with the search bar so bar + popup read as one
                // continuous shape (square joining corners in Theme.qss).
                m_completer->popup()->setMinimumWidth(m_searchBar->width());
                m_completer->popup()->setMaximumWidth(m_searchBar->width());
                m_completer->complete();
            }
        });
    }
    return QObject::eventFilter(watched, event);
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

    // Preload cover art for the dropdown rows (keyed by display text, the
    // same key the delegate queries).
    for (const ChartTrack &track : tracks) {
        if (!track.artworkUrl.isEmpty())
            ArtworkCache::instance()->requestArtwork(
                QStringLiteral("chart:") + formatTrack(track), track.artworkUrl);
    }

    m_tracks = tracks;
    rebuildModel();
    qInfo() << "CountryChartsManager: loaded" << tracks.size()
            << "iTunes chart tracks for" << m_country;
    emit chartsUpdated(m_tracks);
}

void CountryChartsManager::rebuildModel()
{
    // Search history first (plain queries, so the completer's default
    // activation fills the bar with a runnable search), then the chart.
    QStringList items = m_history;
    items.reserve(m_history.size() + m_tracks.size());
    for (const ChartTrack &track : m_tracks)
        items.append(formatTrack(track));
    m_model->setStringList(items);
}

void CountryChartsManager::onCompleterActivated(const QString &displayText)
{
    for (const ChartTrack &track : m_tracks) {
        if (formatTrack(track) != displayText)
            continue;
        if (m_searchBar) {
            // Replace the "#12  Title - Artist" display string with the
            // clean query the search page expects.
            m_searchBar->setText(track.artist.isEmpty()
                                     ? track.title
                                     : track.title + QStringLiteral(" - ") + track.artist);
        }
        emit trackSelected(track.title, track.artist);
        return;
    }
    // History entries fall through: QCompleter's default activation fills
    // the bar with the query text, which runs the search. MainWindow then
    // records it via SearchPage (historyChanged -> setSearchHistory).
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
