#include "LibrarySidebar.h"

#include "ArtworkCache.h"
#include "LocalFileImporter.h"
#include "LocalLibrary.h"
#include "ModalDialog.h"
#include "PlayerController.h"
#include "SpotifyClient.h"
#include "YtDlp.h"

#include "Theme.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QAbstractButton>
#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QParallelAnimationGroup>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPropertyAnimation>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QPushButton>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>


using namespace moodify;
namespace {

enum LibraryRole {
    TitleRole = Qt::UserRole + 1,
    SubtitleRole,
    CoverKeyRole,
    Color1Role,
    Color2Role,
    PinRole,
    CircularRole,
    KindRole,
    IdRole,
    RemoteIdRole,
    FolderIdRole
};

class LibraryDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);

        // Reference-style frosted rows: translucent pill when selected,
        // softer wash on hover, small cover, generous padding.
        const QRect row = option.rect;
        const QRect pill = row.adjusted(6, 3, -6, -3);
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        if (selected || hovered) {
            // Light sanded sidebar: white pills with a faint dark edge.
            // Dark-mode sidebar: faint white-glass pills instead.
            QPainterPath path;
            path.addRoundedRect(QRectF(pill), 12, 12);
            if (Theme::darkMode()) {
                painter->fillPath(path, QColor(255, 255, 255, selected ? 64 : 34));
                painter->setPen(QColor(255, 255, 255, 30));
            } else {
                painter->fillPath(path, QColor(255, 255, 255, selected ? 185 : 130));
                painter->setPen(QColor(0, 0, 0, 22));
            }
            painter->drawPath(path);
            painter->setPen(Qt::NoPen);
        }

        const int folderIndent = index.data(FolderIdRole).toInt() > 0 ? 18 : 0;
        const QRect cover(pill.left() + 8 + folderIndent, row.center().y() - 18, 36, 36);
        const QString key = index.data(CoverKeyRole).toString();
        const QColor c1 = index.data(Color1Role).value<QColor>();
        const QColor c2 = index.data(Color2Role).value<QColor>();
        const bool circular = index.data(CircularRole).toBool();

        QPainterPath clip;
        if (circular)
            clip.addEllipse(QRectF(cover));
        else
            clip.addRoundedRect(QRectF(cover), 8, 8);
        painter->save();
        painter->setClipPath(clip);
        moodify::ArtworkCache::instance()->registerInterest(key, option.widget);
        painter->drawPixmap(cover, Theme::cover(key, c1, c2, 36));
        painter->restore();

        const int x = cover.right() + 12;
        const int width = pill.right() - x - 24;
        const QString titleText = index.data(TitleRole).toString();
        const QString subtitleText = index.data(SubtitleRole).toString();
        painter->setFont(Theme::font(13, QFont::DemiBold));
        painter->setPen(Theme::panelText(option.widget));
        painter->drawText(QRect(x, row.center().y() - 15, width, 18),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(titleText, Qt::ElideRight, width));
        painter->setFont(Theme::font(11));
        painter->setPen(Theme::panelMuted(option.widget));
        painter->drawText(QRect(x, row.center().y() + 3, width, 16),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(subtitleText, Qt::ElideRight, width));

        if (index.data(PinRole).toBool()) {
            const QPixmap pin = Theme::iconPixmap(
                QStringLiteral("pin"), Theme::panelMuted(option.widget), 13);
            painter->drawPixmap(pill.right() - 20, row.center().y() - 6, pin);
        }

        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        Q_UNUSED(option)
        Q_UNUSED(index)
        return QSize(0, 56);
    }
};

// One option row in the create popover: frosted icon badge, bold title,
// muted subtitle, optional badge pill (e.g. "Beta").
class CreateMenuRow : public QWidget
{
public:
    CreateMenuRow(const QString &iconName, const QColor &iconColor, const QString &title,
                  const QString &subtitle, const QString &badge, QWidget *parent)
        : QWidget(parent)
        , m_title(title)
        , m_subtitle(subtitle)
        , m_badge(badge)
    {
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
        setFixedHeight(subtitle.isEmpty() ? 44 : 52);
        setAccessibleName(title);
        m_icon = Theme::iconPixmap(iconName, iconColor, 17);
    }

    std::function<void()> onActivated;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        const bool dark = Theme::darkMode();
        if (m_hover) {
            QPainterPath path;
            path.addRoundedRect(QRectF(rect()).adjusted(6, 2, -6, -2), 12, 12);
            painter.fillPath(path, dark ? QColor(255, 255, 255, 18) : QColor(0, 0, 0, 14));
        }

        const QRect badgeRect(14, height() / 2 - 16, 32, 32);
        painter.setPen(dark ? QColor(255, 255, 255, 40) : QColor(0, 0, 0, 18));
        painter.setBrush(dark ? QColor(255, 255, 255, 28) : QColor(255, 255, 255, 150));
        painter.drawEllipse(badgeRect);
        painter.drawPixmap(badgeRect.center() - QPoint(m_icon.width() / 2, m_icon.height() / 2),
                           m_icon);

        const int textX = badgeRect.right() + 10;
        const int textW = width() - textX - 12;
        const int titleY = m_subtitle.isEmpty() ? height() / 2 - 9 : height() / 2 - 15;

        const QFont titleFont = Theme::font(14, QFont::DemiBold);
        painter.setFont(titleFont);
        painter.setPen(dark ? Theme::text() : QColor(0x1D, 0x1D, 0x1F));
        const int badgeReserve = m_badge.isEmpty() ? 0 : 64;
        const QString shownTitle = QFontMetrics(titleFont).elidedText(
            m_title, Qt::ElideRight, qMax(10, textW - badgeReserve));
        const int titleAdvance = QFontMetrics(titleFont).horizontalAdvance(shownTitle);
        painter.drawText(QRect(textX, titleY, textW, 18), Qt::AlignLeft | Qt::AlignVCenter,
                         shownTitle);

        if (!m_badge.isEmpty()) {
            painter.setFont(Theme::font(10, QFont::Bold));
            const int badgeW = QFontMetrics(painter.font()).horizontalAdvance(m_badge) + 16;
            const QRect badge(textX + titleAdvance + 8, titleY + 1, badgeW, 18);
            if (badge.right() <= width() - 12) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(Theme::green());
                painter.drawRoundedRect(badge, 9, 9);
                painter.setPen(Qt::white);
                painter.drawText(badge, Qt::AlignCenter, m_badge);
            }
        }

        if (!m_subtitle.isEmpty()) {
            painter.setFont(Theme::font(12));
            painter.setPen(dark ? Theme::muted() : QColor(0x55, 0x56, 0x5E));
            painter.drawText(QRect(textX, height() / 2 + 3, textW, 16),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             painter.fontMetrics().elidedText(m_subtitle, Qt::ElideRight, textW));
        }
    }

    void enterEvent(QEnterEvent *event) override
    {
        m_hover = true;
        update();
        QWidget::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hover = false;
        update();
        QWidget::leaveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            const QPointer<CreateMenuRow> self(this);
            if (onActivated)
                onActivated();
            if (!self)
                return;
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    QPixmap m_icon;
    QString m_title;
    QString m_subtitle;
    QString m_badge;
    bool m_hover = false;
};

// Frosted-glass backdrop: downscale+upscale blur (two passes) plus a
// gentle desaturation of whatever is behind the popover, so the panel
// reads as real translucent frosted glass over the live UI.
QPixmap frostedGlassCapture(const QPixmap &src)
{
    if (src.isNull())
        return {};
    QImage small = src.toImage().scaled(qMax(1, src.width() / 8),
                                        qMax(1, src.height() / 8),
                                        Qt::IgnoreAspectRatio,
                                        Qt::SmoothTransformation);
    small = small.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < small.height(); ++y) {
        for (int x = 0; x < small.width(); ++x) {
            const QColor c = small.pixelColor(x, y);
            const int lum = (c.red() * 299 + c.green() * 587 + c.blue() * 114) / 1000;
            small.setPixelColor(x, y,
                                QColor(int(c.red() + (lum - c.red()) * 0.35),
                                       int(c.green() + (lum - c.green()) * 0.35),
                                       int(c.blue() + (lum - c.blue()) * 0.35)));
        }
    }
    const QImage tiny = small.scaled(qMax(1, small.width() / 2),
                                     qMax(1, small.height() / 2),
                                     Qt::IgnoreAspectRatio,
                                     Qt::SmoothTransformation);
    const QImage blurred = tiny.scaled(src.size(), Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
    return QPixmap::fromImage(blurred);
}

// Spotify-style "Create" popover: frosted dark card with header
// (✕ Create ⤢) and option rows,.fade-in on show, Popup flag so it
// dismisses on outside click/Esc like a system menu.
constexpr int kCreateMenuRadius = 20;

class CreateMenuPopover : public QWidget
{
public:
    explicit CreateMenuPopover(QWidget *parent = nullptr) : QWidget(parent)
    {
        setWindowFlags(Qt::Popup | Qt::FramelessWindowHint
                       | Qt::NoDropShadowWindowHint);
        Theme::roundPopup(this, kCreateMenuRadius);
        setAttribute(Qt::WA_DeleteOnClose);
        setObjectName(QStringLiteral("CreateMenuPopover"));

        m_layout = new QVBoxLayout(this);
        m_layout->setContentsMargins(8, 8, 8, 8);
        m_layout->setSpacing(2);

        auto *header = new QWidget(this);
        header->setFixedHeight(34);
        auto *headerLayout = new QHBoxLayout(header);
        headerLayout->setContentsMargins(4, 2, 4, 6);
        headerLayout->setSpacing(4);
        const QColor inkMuted = Theme::darkMode() ? Theme::muted() : QColor(0x55, 0x56, 0x5E);
        auto *closeBtn = new QToolButton(header);
        closeBtn->setObjectName(QStringLiteral("IconButton"));
        closeBtn->setIcon(Theme::icon(QStringLiteral("close"), inkMuted, 16));
        closeBtn->setFixedSize(28, 28);
        closeBtn->setCursor(Qt::PointingHandCursor);
        connect(closeBtn, &QToolButton::clicked, this, &QWidget::close);
        auto *title = new QLabel(QStringLiteral("Create"), header);
        title->setFont(Theme::font(15, QFont::DemiBold));
        title->setStyleSheet(QStringLiteral("color:%1;").arg(
            (Theme::darkMode() ? Theme::text() : QColor(0x1D, 0x1D, 0x1F)).name()));
        auto *expandBtn = new QToolButton(header);
        expandBtn->setObjectName(QStringLiteral("IconButton"));
        expandBtn->setIcon(Theme::icon(QStringLiteral("maximize"), inkMuted, 14));
        expandBtn->setFixedSize(28, 28);
        expandBtn->setCursor(Qt::PointingHandCursor);
        expandBtn->setToolTip(QStringLiteral("Create playlist"));
        connect(expandBtn, &QToolButton::clicked, this, [this] {
            if (onExpand)
                onExpand();
        });
        headerLayout->addWidget(closeBtn);
        headerLayout->addWidget(title);
        headerLayout->addStretch(1);
        headerLayout->addWidget(expandBtn);
        m_layout->addWidget(header);
    }

    // Open animation: fade + slide in from the anchor edge, through
    // windowOpacity.
    void animateOpen(const QPoint &finalPos, bool upward)
    {
        setWindowOpacity(0.0);
        const QPoint startPos = finalPos + QPoint(0, upward ? 10 : -10);
        move(startPos);
        auto *fade = new QPropertyAnimation(this, "windowOpacity", this);
        fade->setDuration(220);
        fade->setStartValue(0.0);
        fade->setEndValue(1.0);
        fade->setEasingCurve(Theme::easeOutQuint());
        auto *slide = new QPropertyAnimation(this, "pos", this);
        slide->setDuration(220);
        slide->setStartValue(startPos);
        slide->setEndValue(finalPos);
        slide->setEasingCurve(Theme::easeOutQuint());
        auto *group = new QParallelAnimationGroup(this);
        group->addAnimation(fade);
        group->addAnimation(slide);
        connect(group, &QParallelAnimationGroup::finished, this,
                [this] { setWindowOpacity(1.0); });
        group->start(QAbstractAnimation::DeleteWhenStopped);
    }

    std::function<void()> onExpand;

    void addRow(CreateMenuRow *row) { m_layout->addWidget(row); }

    void addDivider()
    {
        auto *divider = new QFrame(this);
        divider->setObjectName(QStringLiteral("CreateMenuDivider"));
        divider->setStyleSheet(Theme::darkMode()
                                   ? QStringLiteral("background: rgba(255, 255, 255, 28);")
                                   : QStringLiteral("background: rgba(0, 0, 0, 26);"));
        divider->setFixedHeight(1);
        m_layout->addWidget(divider);
    }

    // Trailing stretch absorbs surplus height so fixed-height rows keep
    // their natural pitch instead of extra space being spread between them.
    void addStretchAtEnd() { m_layout->addStretch(1); }

    void setFrostedBackdrop(const QPixmap &pixmap) { m_backdrop = pixmap; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!isVisible())
            return;
        QPainter painter(this);
        if (!painter.isActive())
            return;
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kCreateMenuRadius,
                            kCreateMenuRadius);
        // Frosted glass: blurred capture of what's behind, under a
        // translucent tint. Opaque window: Theme::roundPopup masks the
        // corners, so the whole rect is painted, from a solid base when the
        // capture failed (e.g. offscreen platform).
        const bool hasBackdrop = !m_backdrop.isNull();
        if (hasBackdrop) {
            painter.drawPixmap(QRectF(rect()), m_backdrop,
                               QRectF(0, 0, m_backdrop.width(), m_backdrop.height()));
        } else {
            painter.fillRect(rect(), Theme::darkMode() ? Theme::card().darker(112)
                                                       : QColor(246, 246, 248));
        }
        // Surface follows the app theme: sanded white glass in light
        // mode, accent-tinted dark glass in dark mode (previously the
        // popover was always white, clashing with dark-mode UI).
        QLinearGradient glass(QPointF(0, 0), QPointF(0, height()));
        if (Theme::darkMode()) {
            QColor top = Theme::card().lighter(118);
            top.setAlpha(hasBackdrop ? 208 : 238);
            QColor mid = Theme::card();
            mid.setAlpha(hasBackdrop ? 196 : 226);
            QColor bottom = Theme::card().darker(112);
            bottom.setAlpha(hasBackdrop ? 184 : 214);
            glass.setColorAt(0.0, top);
            glass.setColorAt(0.45, mid);
            glass.setColorAt(1.0, bottom);
            painter.fillPath(path, glass);
            painter.setPen(QColor(255, 255, 255, 46));
            painter.drawPath(path);
            painter.setPen(QColor(255, 255, 255, 70));
        } else {
            glass.setColorAt(0.0, QColor(255, 255, 255, hasBackdrop ? 125 : 232));
            glass.setColorAt(0.45, QColor(255, 255, 255, hasBackdrop ? 110 : 218));
            glass.setColorAt(1.0, QColor(255, 255, 255, hasBackdrop ? 95 : 204));
            painter.fillPath(path, glass);
            painter.setPen(QColor(0, 0, 0, 38));
            painter.drawPath(path);
            painter.setPen(QColor(255, 255, 255, 120));
        }
        painter.drawLine(22, 1, width() - 22, 1);
    }

private:
    QVBoxLayout *m_layout = nullptr;
    QPixmap m_backdrop;
};

enum class SpotifyLinkKind { Invalid, Playlist, Album };

// Accepts open.spotify.com[/intl-xx]/playlist/<id>[?si=...] and
// spotify:playlist:<id>; the id is 22 base62 characters.
SpotifyLinkKind parseSpotifyLink(const QString &text, QString *id)
{
    static const QRegularExpression urlPattern(
        QStringLiteral(R"(^(?:https?://)?open\.spotify\.com/(?:embed/)?(?:intl-[A-Za-z-]+/)?)"
                       R"((playlist|album)/([0-9A-Za-z]{22})(?:[/?#].*)?$)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression uriPattern(
        QStringLiteral(R"(^spotify:(playlist|album):([0-9A-Za-z]{22})$)"),
        QRegularExpression::CaseInsensitiveOption);

    const QString trimmed = text.trimmed();
    QRegularExpressionMatch match = urlPattern.match(trimmed);
    if (!match.hasMatch())
        match = uriPattern.match(trimmed);
    if (!match.hasMatch())
        return SpotifyLinkKind::Invalid;
    if (id)
        *id = match.captured(2);
    return match.captured(1).compare(QLatin1String("playlist"), Qt::CaseInsensitive) == 0
        ? SpotifyLinkKind::Playlist
        : SpotifyLinkKind::Album;
}

}

LibrarySidebar::LibrarySidebar(QWidget *parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("Sidebar"));
    // Required for the QSS sanded-glass background to paint at all.
    setAttribute(Qt::WA_StyledBackground);
    // (sanded-glass background comes from the app stylesheet)
    setMinimumWidth(220);
    setMaximumWidth(420);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(8, 8, 8, 8);
    outer->setSpacing(0);

    m_content = new QWidget(this);
    auto *contentLayout = new QVBoxLayout(m_content);
    contentLayout->setContentsMargins(4, 4, 4, 4);
    contentLayout->setSpacing(8);

    // Header as a frosted profile-style chip (reference sidebar).
    auto *headerChip = new QFrame(m_content);
    headerChip->setObjectName(QStringLiteral("SidebarHeaderChip"));
    auto *header = new QHBoxLayout(headerChip);
    header->setContentsMargins(10, 6, 6, 6);
    header->setSpacing(2);
    auto *libraryButton = new QToolButton(headerChip);
    libraryButton->setObjectName(QStringLiteral("IconButton"));
    libraryButton->setIcon(Theme::icon(QStringLiteral("library"), Theme::panelText(libraryButton), 20));
    libraryButton->setToolTip(QStringLiteral("Your Library"));
    auto *libraryLabel = new QLabel(QStringLiteral("Your Library"), headerChip);
    libraryLabel->setFont(Theme::font(15, QFont::Bold));
    auto *addButton = new QToolButton(headerChip);
    addButton->setObjectName(QStringLiteral("IconButton"));
    addButton->setIcon(Theme::icon(QStringLiteral("plus"), Theme::panelMuted(addButton), 18));
    addButton->setToolTip(QStringLiteral("Create playlist or folder"));
    addButton->setCheckable(true);
    auto *collapseButton = new QToolButton(headerChip);
    collapseButton->setObjectName(QStringLiteral("IconButton"));
    collapseButton->setIcon(Theme::icon(QStringLiteral("chevron-left"), Theme::panelMuted(collapseButton), 16));
    collapseButton->setToolTip(QStringLiteral("Collapse Your Library"));
    header->addWidget(libraryButton);
    header->addWidget(libraryLabel);
    header->addStretch(1);
    header->addWidget(addButton);
    header->addWidget(collapseButton);
    contentLayout->addWidget(headerChip);

    connect(addButton, &QToolButton::clicked, this, [this, addButton] {
        showCreateMenu(addButton);
    });

    // Filter chips live in a wrapping grid: one row when the sidebar is
    // wide, 2x2 when narrow, so they are never clipped by the panel edge.
    m_chipsLayout = new QGridLayout;
    m_chipsLayout->setContentsMargins(0, 0, 0, 0);
    m_chipsLayout->setHorizontalSpacing(6);
    m_chipsLayout->setVerticalSpacing(6);
    auto makeChip = [this](const QString &text) {
        auto *chip = new QPushButton(text, m_content);
        chip->setProperty("chip", true);
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFixedHeight(28);
        chip->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(chip, &QPushButton::clicked, this, &LibrarySidebar::applyFilterState);
        m_chips.append(chip);
        return chip;
    };
    m_playlistsChip = makeChip(QStringLiteral("Playlists"));
    m_artistsChip = makeChip(QStringLiteral("Artists"));
    m_albumsChip = makeChip(QStringLiteral("Albums"));
    m_podcastsChip = makeChip(QStringLiteral("Podcasts"));
    contentLayout->addLayout(m_chipsLayout);
    relayoutChips();

    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(6);
    m_search = new QLineEdit(m_content);
    m_search->setObjectName(QStringLiteral("SidebarSearch"));
    m_search->setPlaceholderText(QStringLiteral("Search library"));
    m_search->setMinimumWidth(0);
    m_search->addAction(Theme::icon(QStringLiteral("search"), Theme::panelMuted(m_search), 14),
                        QLineEdit::LeadingPosition);
    m_search->setClearButtonEnabled(true);
    m_sort = new QComboBox(m_content);
    m_sort->addItems({QStringLiteral("Recents"), QStringLiteral("Recently Added"),
                      QStringLiteral("Alphabetical")});
    m_sort->setFixedWidth(112);
    searchRow->addWidget(m_search, 1);
    searchRow->addWidget(m_sort);
    contentLayout->addLayout(searchRow);

    m_list = new QListWidget(m_content);
    m_list->setItemDelegate(new LibraryDelegate(m_list));
    m_list->setMouseTracking(true);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setSpacing(0);
    contentLayout->addWidget(m_list, 1);

    // Footer create row (reference-style "+ Create playlist").
    auto *createButton = new QPushButton(
        Theme::icon(QStringLiteral("plus"), Theme::panelText(m_content), 16),
        QStringLiteral("Create playlist"), m_content);
    createButton->setObjectName(QStringLiteral("SidebarCreate"));
    createButton->setCursor(Qt::PointingHandCursor);
    createButton->setCheckable(true);
    // Trailing chevron affordance: this button opens the create dropdown.
    auto *createLayout = new QHBoxLayout(createButton);
    createLayout->setContentsMargins(0, 0, 10, 0);
    createLayout->addStretch(1);
    auto *chevron = new QLabel(createButton);
    chevron->setPixmap(Theme::iconPixmap(QStringLiteral("chevron-down"),
                                         Theme::panelMuted(createButton), 12));
    chevron->setAttribute(Qt::WA_TransparentForMouseEvents);
    createLayout->addWidget(chevron);
    contentLayout->addWidget(createButton);
    connect(createButton, &QPushButton::clicked, this, [this, createButton] {
        showCreateMenu(createButton);
    });

    m_rail = new QWidget(this);
    auto *railLayout = new QVBoxLayout(m_rail);
    railLayout->setContentsMargins(0, 4, 0, 4);
    railLayout->setSpacing(8);
    auto *railLibrary = new QToolButton(m_rail);
    railLibrary->setObjectName(QStringLiteral("IconButton"));
    railLibrary->setIcon(Theme::icon(QStringLiteral("library"), Theme::panelText(railLibrary), 22));
    railLibrary->setToolTip(QStringLiteral("Your Library"));
    auto *railAdd = new QToolButton(m_rail);
    railAdd->setObjectName(QStringLiteral("IconButton"));
    railAdd->setIcon(Theme::icon(QStringLiteral("plus"), Theme::panelMuted(railAdd), 18));
    railAdd->setCheckable(true);
    auto *railExpand = new QToolButton(m_rail);
    railExpand->setObjectName(QStringLiteral("IconButton"));
    railExpand->setIcon(Theme::icon(QStringLiteral("chevron-right"), Theme::panelMuted(railExpand), 16));
    railExpand->setToolTip(QStringLiteral("Expand Your Library"));
    railLayout->addWidget(railLibrary, 0, Qt::AlignHCenter);
    railLayout->addWidget(railAdd, 0, Qt::AlignHCenter);
    railLayout->addStretch(1);
    railLayout->addWidget(railExpand, 0, Qt::AlignHCenter);
    m_rail->hide();

    outer->addWidget(m_content);
    outer->addWidget(m_rail);

    connect(collapseButton, &QToolButton::clicked, this, [this] { setCollapsed(true); });
    connect(libraryButton, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    connect(railLibrary, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    connect(railExpand, &QToolButton::clicked, this, [this] { setCollapsed(false); });
    connect(railAdd, &QToolButton::clicked, this, [this, railAdd] {
        showCreateMenu(railAdd);
    });
    connect(m_search, &QLineEdit::textChanged, this, &LibrarySidebar::rebuildList);
    connect(m_sort, &QComboBox::currentIndexChanged, this, &LibrarySidebar::rebuildList);
    // Folders rename inline in the row (same as playlist titles in the
    // playlist header): double-click a folder to edit its name.
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item->data(KindRole).toString() == QLatin1String("local-folder"))
            startFolderRename(item->data(FolderIdRole).toInt());
    });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const QString kind = item->data(KindRole).toString();
        const int id = item->data(IdRole).toInt();
        if (kind == QLatin1String("liked"))
            emit openLikedSongsRequested();
        else if (kind == QLatin1String("spotify-liked"))
            emit openSpotifyLikedSongsRequested();
        else if (kind == QLatin1String("youtube-liked"))
            emit openYouTubeLikedRequested();
        else if (kind == QLatin1String("spotify"))
            emit openSpotifyPlaylistRequested(item->data(RemoteIdRole).toString());
        else if (kind == QLatin1String("saved-album"))
            emit openSavedAlbumRequested(item->data(TitleRole).toString());
        else if (kind == QLatin1String("saved-artist"))
            emit openSavedArtistRequested(item->data(TitleRole).toString());
        else if (kind == QLatin1String("saved-playlist")) {
            const QString packed = item->data(RemoteIdRole).toString();
            const QStringList parts = packed.split(QLatin1Char(':'));
            emit openSavedPlaylistRequested(parts.value(0), parts.value(1),
                                            item->data(TitleRole).toString());
        }
        else if (kind == QLatin1String("local-folder")) {
            const int folderId = item->data(FolderIdRole).toInt();
            if (m_expandedFolders.contains(folderId))
                m_expandedFolders.remove(folderId);
            else
                m_expandedFolders.insert(folderId);
            rebuildList();
        }
        else if (kind == QLatin1String("local-playlist"))
            emit openLocalPlaylistRequested(item->data(RemoteIdRole).toString().toInt());
        else if (kind == QLatin1String("artist"))
            emit openArtistRequested(id);
        else if (kind == QLatin1String("album"))
            emit openAlbumRequested(id);
        else
            emit openPlaylistRequested(id);
    });

    populateItems();
    reloadLocalPlaylists();
    connect(LocalLibrary::instance(), &LocalLibrary::libraryChanged, this,
            &LibrarySidebar::reloadLocalPlaylists);

    SpotifyClient *spotify = Backend::instance()->spotify();
    connect(spotify, &SpotifyClient::playlistImported, this,
            [this](const QString &title, const QString &coverUrl, const QVector<Track> &tracks,
                   bool capped) {
                if (!m_importingSpotify)
                    return;
                finishSpotifyImport();

                QString name = title.trimmed();
                if (name.isEmpty())
                    name = QStringLiteral("Spotify playlist");
                const int playlistId = LocalLibrary::instance()->createPlaylist(name, coverUrl);
                if (playlistId <= 0) {
                    ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                                        QStringLiteral("Could not create the playlist "
                                                       "(local database unavailable)."));
                    return;
                }

                const int added = LocalLibrary::instance()->addTracks(playlistId, tracks);
                if (added == 0) {
                    LocalLibrary::instance()->deletePlaylist(playlistId);
                    ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                                        QStringLiteral("No songs could be added to the playlist."));
                    return;
                }
                emit openLocalPlaylistRequested(playlistId);

                QStringList withoutArtwork;
                for (const Track &track : tracks) {
                    if (track.artworkUrl.isEmpty())
                        withoutArtwork << track.id;
                }
                Backend::instance()->spotify()->resolveTrackArtwork(
                    withoutArtwork, [playlistId](const QHash<QString, QString> &found) {
                        LocalLibrary::instance()->setTrackArtwork(playlistId, found);
                    });

                QString message = QStringLiteral("Imported %1 tracks into \"%2\".")
                                      .arg(added)
                                      .arg(name);
                if (capped)
                    message += QStringLiteral(
                        "\n\nSpotify's public page shows at most %1 songs, so a longer "
                        "playlist may be incomplete. Connect Spotify in Settings to import "
                        "every song.")
                                   .arg(SpotifyClient::kEmbedTrackCap);
                ModalDialog::inform(this, QStringLiteral("Import from Spotify"), message);
            });
    connect(spotify, &SpotifyClient::playlistImportFailed, this,
            [this](const QString &error) {
                if (!m_importingSpotify)
                    return;
                finishSpotifyImport();
                ModalDialog::inform(this, QStringLiteral("Import from Spotify"), error);
            });
}

void LibrarySidebar::populateItems()
{
    m_items.clear();

    // Only the pinned Liked Songs entry is seeded here; real playlists
    // (Spotify/YouTube/saved) are appended via setSpotifyLibrary() /
    // setYouTubeLibrary() / SavedLibrary. The former placeholder sample
    // playlists have been removed.
    m_items.append({QStringLiteral("Liked Songs"), QStringLiteral("Playlist"),
                    QStringLiteral("Liked Songs"), QColor("#1DB954"), QColor("#14532D"),
                    QStringLiteral("liked"), -1, true, false});

}

void LibrarySidebar::relayoutChips()
{
    if (!m_chipsLayout)
        return;

    const int available = m_content ? m_content->width() - 8 : width() - 24;
    const int columns = available >= 330 ? 4 : 2;
    if (columns == m_chipsColumns && m_chipsLayout->count() == m_chips.size())
        return;
    m_chipsColumns = columns;

    while (QLayoutItem *item = m_chipsLayout->takeAt(0))
        delete item;

    for (int i = 0; i < m_chips.size(); ++i)
        m_chipsLayout->addWidget(m_chips.at(i), i / columns, i % columns);
    for (int column = 0; column < 4; ++column)
        m_chipsLayout->setColumnStretch(column, column < columns ? 1 : 0);
}

void LibrarySidebar::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    relayoutChips();
}

void LibrarySidebar::reloadLocalPlaylists()
{
    removeSavedItemsOfKind(QStringLiteral("local-playlist"));
    removeSavedItemsOfKind(QStringLiteral("local-folder"));

    const QVector<LocalPlaylist> playlists = LocalLibrary::instance()->playlists();
    const auto appendPlaylist = [this](const LocalPlaylist &playlist) {
        const uint seed = uint(qHash(playlist.name));
        ItemData item;
        item.title = playlist.name;
        item.subtitle = playlist.trackCount > 0
            ? QStringLiteral("Playlist • %1 songs").arg(playlist.trackCount)
            : QStringLiteral("Playlist");
        item.coverKey = !playlist.coverUrl.isEmpty()
            ? playlist.coverUrl
            : playlist.firstCoverKey.isEmpty() ? playlist.name : playlist.firstCoverKey;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("local-playlist");
        item.remoteId = QString::number(playlist.id);
        item.folderId = playlist.folderId;
        m_items.append(item);
        const QString artworkUrl = !playlist.coverUrl.isEmpty() ? playlist.coverUrl
                                                                : playlist.firstArtworkUrl;
        if (!artworkUrl.isEmpty())
            ArtworkCache::instance()->requestArtwork(item.coverKey, artworkUrl);
    };

    // Folders first (each followed by its playlists), then unfiled ones.
    for (const LocalFolder &folder : LocalLibrary::instance()->folders()) {
        const uint seed = uint(qHash(folder.name));
        ItemData folderItem;
        folderItem.title = folder.name;
        folderItem.subtitle = folder.playlistCount == 1
            ? QStringLiteral("Folder • 1 playlist")
            : QStringLiteral("Folder • %1 playlists").arg(folder.playlistCount);
        folderItem.coverKey = folder.name;
        folderItem.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        folderItem.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        folderItem.kind = QStringLiteral("local-folder");
        folderItem.remoteId = QString::number(folder.id);
        folderItem.folderId = folder.id;
        m_items.append(folderItem);

        for (const LocalPlaylist &playlist : playlists) {
            if (playlist.folderId == folder.id)
                appendPlaylist(playlist);
        }
    }
    for (const LocalPlaylist &playlist : playlists) {
        if (playlist.folderId == 0)
            appendPlaylist(playlist);
    }
    rebuildList();
}

void LibrarySidebar::createLocalPlaylist()
{
    // No name prompt: create with a default (unique) name and open the
    // playlist page, where the title can be renamed inline in the header.
    QString name = QStringLiteral("My Playlist");
    QSet<QString> existing;
    for (const LocalPlaylist &playlist : LocalLibrary::instance()->playlists())
        existing.insert(playlist.name);
    for (int n = 2; existing.contains(name); ++n)
        name = QStringLiteral("My Playlist %1").arg(n);

    const int id = LocalLibrary::instance()->createPlaylist(name);
    if (id > 0) {
        emit openLocalPlaylistRequested(id);
    } else {
        ModalDialog::inform(this, QStringLiteral("Create playlist"),
                            QStringLiteral("Could not create the playlist "
                                           "(local database unavailable)."));
    }
}

void LibrarySidebar::finishSpotifyImport()
{
    m_importingSpotify = false;
    unsetCursor();
}

void LibrarySidebar::importSpotifyPlaylist()
{
    if (m_importingSpotify) {
        ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                            QStringLiteral("A playlist is already being imported."));
        return;
    }

    bool ok = false;
    const QString link = ModalDialog::getText(
                             this, QStringLiteral("Import from Spotify"),
                             QStringLiteral("Paste a Spotify playlist link"), QString(),
                             QStringLiteral("Import"), &ok)
                             .trimmed();
    if (!ok || link.isEmpty())
        return;

    QString playlistId;
    switch (parseSpotifyLink(link, &playlistId)) {
    case SpotifyLinkKind::Playlist:
        break;
    case SpotifyLinkKind::Album:
        ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                            QStringLiteral("Albums can't be imported yet. Paste a playlist link."));
        return;
    case SpotifyLinkKind::Invalid:
        ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                            QStringLiteral("That doesn't look like a Spotify playlist link. Use a "
                                           "link like https://open.spotify.com/playlist/... or "
                                           "spotify:playlist:..."));
        return;
    }

    m_importingSpotify = true;
    setCursor(Qt::BusyCursor);
    Backend::instance()->spotify()->importPlaylist(playlistId);
}

void LibrarySidebar::setChartTracks(const QList<moodify::ChartTrack> &tracks)
{
    m_chartTracks = tracks;
}

void LibrarySidebar::createBlendPlaylist()
{
    QVector<Track> pool;
    QSet<QString> seen;
    const auto addToPool = [&pool, &seen](Track track) {
        const QString key = track.title.toLower() + QLatin1Char('|')
            + track.artist.toLower();
        if (seen.contains(key))
            return;
        seen.insert(key);
        ensureDisplayData(track);
        pool.append(track);
    };

    const QVector<Track> history = PlayerController::instance()->playHistory();
    for (int i = 0; i < 15 && pool.size() < 25; ++i) {
        if (i < history.size())
            addToPool(history.at(i));
        if (i < m_chartTracks.size() && pool.size() < 25) {
            const moodify::ChartTrack &chart = m_chartTracks.at(i);
            Track track;
            track.title = chart.title;
            track.artist = chart.artist;
            track.artworkUrl = chart.artworkUrl;
            track.coverKey = QStringLiteral("chart:#%1  %2%3")
                                 .arg(chart.rank)
                                 .arg(chart.title,
                                      chart.artist.isEmpty()
                                          ? QString()
                                          : QStringLiteral(" - ") + chart.artist);
            addToPool(track);
        }
    }

    if (pool.isEmpty()) {
        ModalDialog::inform(
            this, QStringLiteral("Blend"),
            QStringLiteral("Play some songs first — your blend needs listening "
                           "history or chart data."));
        return;
    }

    const int id = LocalLibrary::instance()->createPlaylist(QStringLiteral("Blend"));
    if (id < 0) {
        ModalDialog::inform(this, QStringLiteral("Blend"),
                            QStringLiteral("Could not create the playlist "
                                           "(local database unavailable)."));
        return;
    }
    for (const Track &track : pool)
        LocalLibrary::instance()->addTrack(id, track);
    emit openLocalPlaylistRequested(id);
}

void LibrarySidebar::importM3uPlaylist()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import playlist"), QString(),
        QStringLiteral("M3U playlists (*.m3u *.m3u8)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        ModalDialog::inform(this, QStringLiteral("Import playlist"),
                            QStringLiteral("Could not read that file."));
        return;
    }
    const QVector<Track> tracks = LocalFileImporter::parsePlaylist(
        QString::fromUtf8(file.readAll()), QFileInfo(path).absolutePath());
    if (tracks.isEmpty()) {
        ModalDialog::inform(this, QStringLiteral("Import playlist"),
                            QStringLiteral("No tracks found in that file."));
        return;
    }
    const QString name = QFileInfo(path).completeBaseName();
    LocalLibrary *library = LocalLibrary::instance();
    const int playlistId = library->createPlaylist(name.isEmpty() ? QStringLiteral("Imported") : name);
    if (playlistId < 0)
        return;
    int added = 0;
    for (const Track &track : tracks) {
        if (library->addTrack(playlistId, track))
            ++added;
    }
    ModalDialog::inform(this, QStringLiteral("Playlist imported"),
                        QStringLiteral("%1 songs imported into “%2”.")
                            .arg(added)
                            .arg(name.isEmpty() ? QStringLiteral("Imported") : name));
    emit openLocalPlaylistRequested(playlistId);
}

void LibrarySidebar::exportM3uPlaylist(int playlistId)
{
    LocalLibrary *library = LocalLibrary::instance();
    QString name;
    for (const LocalPlaylist &playlist : library->playlists()) {
        if (playlist.id == playlistId) {
            name = playlist.name;
            break;
        }
    }
    const QVector<Track> tracks = library->tracks(playlistId);
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export playlist as .m3u"),
        name.isEmpty() ? QStringLiteral("playlist.m3u") : name + QStringLiteral(".m3u"),
        QStringLiteral("M3U playlists (*.m3u)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        ModalDialog::inform(this, QStringLiteral("Export playlist"),
                            QStringLiteral("Could not write that file."));
        return;
    }
    file.write(LocalFileImporter::exportPlaylist(tracks, name).toUtf8());
    file.close();
}

void LibrarySidebar::createFolder()
{
    // No name prompt (same flow as playlists): create with a default
    // unique name, then rename it inline in the sidebar row.
    QString name = QStringLiteral("New Folder");
    QSet<QString> existing;
    for (const LocalFolder &folder : LocalLibrary::instance()->folders())
        existing.insert(folder.name);
    for (int n = 2; existing.contains(name); ++n)
        name = QStringLiteral("New Folder %1").arg(n);

    const int id = LocalLibrary::instance()->createFolder(name);
    if (id > 0) {
        m_expandedFolders.insert(id);
        // createFolder() emitted libraryChanged synchronously, so the
        // list is already rebuilt. Defer the editor by a beat: the create
        // popover (WA_DeleteOnClose) is still being torn down right now,
        // and its deletion would steal focus back from a just-created
        // editor, instantly committing it with the default name.
        QTimer::singleShot(60, this, [this, id] { startFolderRename(id); });
    }
}

void LibrarySidebar::startFolderRename(int folderId)
{
    if (!m_list || m_folderEditor)
        return;

    QListWidgetItem *target = nullptr;
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        if (item->data(KindRole).toString() == QLatin1String("local-folder")
            && item->data(FolderIdRole).toInt() == folderId) {
            target = item;
            break;
        }
    }
    if (!target)
        return;

    m_list->scrollToItem(target);
    const QRect rect = m_list->visualItemRect(target);
    if (rect.isEmpty())
        return;

    // Overlay editor aligned with the title text of the row (the row
    // paints: pill inset 6 + cover 36 + folder indent 18 + gap 12).
    auto *editor = new QLineEdit(m_list->viewport());
    editor->setObjectName(QStringLiteral("FolderRenameEditor"));
    editor->setFont(Theme::font(13, QFont::DemiBold));
    editor->setStyleSheet(QStringLiteral(
        "QLineEdit { background: rgba(255, 255, 255, 190);"
        " border: 1px solid rgba(0, 0, 0, 45); border-radius: 8px;"
        " color: #1D1D1F; padding: 2px 8px; }"));
    editor->setAccessibleName(QStringLiteral("Folder name"));
    editor->setGeometry(rect.x() + 74, rect.y() + 10,
                        qMax(120, rect.width() - 92), rect.height() - 20);
    editor->setText(target->data(TitleRole).toString());
    m_folderEditor = editor;
    editor->show();
    editor->setFocus();
    editor->selectAll();

    connect(editor, &QLineEdit::editingFinished, this, [this, editor, folderId] {
        const QString name = editor->text().trimmed();
        editor->deleteLater();
        // Esc clears the text in QLineEdit, and empty names are invalid:
        // both simply cancel (the row keeps its current name on rebuild).
        if (!name.isEmpty())
            LocalLibrary::instance()->renameFolder(folderId, name);
    });
    // Scrolling the list would strand the overlay: commit via focus-out.
    connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged, editor,
            [editor](int) { editor->clearFocus(); });
}

void LibrarySidebar::showCreateMenu(QWidget *anchor)
{
    if (!anchor)
        return;

    // Dropdown toggle: clicking the anchor while its popover is open
    // closes it. A click on the anchor also closes a Qt::Popup window
    // first (press outside) and then delivers `clicked`, which would
    // immediately reopen it — suppress that reopen within 300 ms of a
    // close triggered from the same anchor.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_createPopover) {
        m_createPopover->close();
        return;
    }
    if (anchor == m_createMenuAnchor && now - m_createMenuClosedMs < 300)
        return;

    auto *popover = new CreateMenuPopover(this);
    popover->setFixedWidth(300);
    m_createPopover = popover;
    m_createMenuAnchor = anchor;
    if (auto *button = qobject_cast<QAbstractButton *>(anchor)) {
        button->setCheckable(true);
        button->setChecked(true);
    }
    connect(popover, &QObject::destroyed, this, [this, anchor] {
        m_createMenuClosedMs = QDateTime::currentMSecsSinceEpoch();
        if (auto *button = qobject_cast<QAbstractButton *>(anchor))
            button->setChecked(false);
    });

    const auto wrap = [this, popover](const std::function<void()> &action) {
        return std::function<void()>([this, popover, action] {
            popover->close();
            // Run the action on the next event-loop pass, after the
            // popover (WA_DeleteOnClose) is actually destroyed: creating
            // the folder's inline editor in the same beat as the close
            // let the popover's deferred deletion steal focus back from
            // the editor, instantly committing it with the default name.
            QTimer::singleShot(0, this, [action] {
                if (action)
                    action();
            });
        });
    };
    popover->onExpand = wrap([this] { createLocalPlaylist(); });

    const auto addRow = [this, popover, &wrap](const QString &icon, const QColor &color,
                                               const QString &title, const QString &subtitle,
                                               const QString &badge,
                                               const std::function<void()> &action) {
        auto *row = new CreateMenuRow(icon, color, title, subtitle, badge, popover);
        row->onActivated = wrap(action);
        popover->addRow(row);
    };

    addRow(QStringLiteral("music"), Theme::green(),
           QStringLiteral("Playlist"), QStringLiteral("Create a playlist with songs or episodes"),
           QString(), [this] { createLocalPlaylist(); });
    addRow(QStringLiteral("friends"), QColor(0x1D, 0x1D, 0x1F), QStringLiteral("Blend"),
           QStringLiteral("Your top tracks, mixed with trending"), QString(),
           [this] { createBlendPlaylist(); });
    addRow(QStringLiteral("spotify"), Theme::green(),
           QStringLiteral("Import from Spotify"), QStringLiteral("Paste a Spotify playlist link"),
           QString(), [this] { importSpotifyPlaylist(); });
    popover->addDivider();
    addRow(QStringLiteral("folder"), QColor(0x1D, 0x1D, 0x1F), QStringLiteral("Folder"),
           QStringLiteral("Organize your playlists"), QString(),
           [this] { createFolder(); });
    addRow(QStringLiteral("download"), QColor(0x1D, 0x1D, 0x1F),
           QStringLiteral("Import playlist (.m3u)"),
           QStringLiteral("Load an .m3u file into a new playlist"), QString(),
           [this] { importM3uPlaylist(); });
    popover->addStretchAtEnd();

    // Measure the laid-out geometry at a generous height (surplus goes to
    // the trailing stretch), then fix the popover to the Folder row's
    // bottom edge. The last layout item is the stretch spacer, so the
    // Folder row is count()-2.
    popover->resize(300, 480);
    popover->layout()->activate();
    const QLayoutItem *lastRow =
        popover->layout()->itemAt(popover->layout()->count() - 2);
    const int popoverHeight = lastRow->geometry().bottom() + 1
        + popover->layout()->contentsMargins().bottom() + 4;
    popover->setFixedSize(300, popoverHeight);

    QPoint pos = anchor->mapToGlobal(QPoint(0, anchor->height() + 8));
    // Keep the popover inside the app window (not just on screen), hugging
    // the sidebar side: clamp to the window frame with an 8px inset, and
    // flip above the anchor when it would overflow the bottom.
    const QRect bounds = window()->frameGeometry().adjusted(8, 8, -8, -8);
    pos.setX(qBound(bounds.left(), pos.x(), bounds.right() - popover->width()));
    if (pos.y() + popover->height() > bounds.bottom())
        pos.setY(qMax(bounds.top(),
                      anchor->mapToGlobal(QPoint(0, 0)).y() - popover->height() - 8));
    const bool opensUpward = pos.y() < anchor->mapToGlobal(QPoint(0, 0)).y();
    // Capture what's behind the popover (before it shows) and blur it for
    // the frosted-glass backdrop.
    if (QScreen *screen = QGuiApplication::screenAt(pos)) {
        const qreal dpr = screen->devicePixelRatio();
        const QPixmap shot = screen->grabWindow(
            0, int(pos.x() * dpr), int(pos.y() * dpr),
            int(popover->width() * dpr), int(popover->height() * dpr));
        if (!shot.isNull())
            popover->setFrostedBackdrop(frostedGlassCapture(shot));
    }
    popover->move(pos);
    popover->animateOpen(pos, opensUpward);
    popover->show();
    popover->raise();
}

void LibrarySidebar::contextMenuEvent(QContextMenuEvent *event)
{
    QListWidgetItem *item = nullptr;
    if (m_list)
        item = m_list->itemAt(m_list->viewport()->mapFrom(this, event->pos()));

    if (item && item->data(KindRole) == QLatin1String("local-folder")) {
        const int folderId = item->data(FolderIdRole).toInt();
        const bool expanded = m_expandedFolders.contains(folderId);

        QMenu menu(this);
        QAction *toggleAction = menu.addAction(expanded ? QStringLiteral("Collapse folder")
                                                         : QStringLiteral("Expand folder"));
        menu.addSeparator();
        QAction *deleteAction = menu.addAction(QStringLiteral("Delete folder"));

        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == toggleAction) {
            if (expanded)
                m_expandedFolders.remove(folderId);
            else
                m_expandedFolders.insert(folderId);
            rebuildList();
        } else if (chosen == deleteAction) {
            // No confirmation dialog: delete immediately (playlists inside
            // the folder become unfiled, per LocalLibrary::deleteFolder).
            m_expandedFolders.remove(folderId);
            LocalLibrary::instance()->deleteFolder(folderId);
        }
        event->accept();
        return;
    }

    if (item && item->data(KindRole) == QLatin1String("local-playlist")) {
        const int playlistId = item->data(RemoteIdRole).toString().toInt();

        // Renaming lives only in the playlist header (inline editor);
        // there is intentionally no rename action here.
        QMenu menu(this);
        QAction *openAction = menu.addAction(QStringLiteral("Open"));

        QMenu *moveMenu = menu.addMenu(QStringLiteral("Move to folder"));
        QAction *noneAction = moveMenu->addAction(QStringLiteral("None"));
        connect(noneAction, &QAction::triggered, this, [this, playlistId] {
            LocalLibrary::instance()->setPlaylistFolder(playlistId, 0);
        });
        for (const LocalFolder &folder : LocalLibrary::instance()->folders()) {
            QAction *folderAction = moveMenu->addAction(folder.name);
            connect(folderAction, &QAction::triggered, this,
                    [this, playlistId, folderId = folder.id] {
                        m_expandedFolders.insert(folderId);
                        LocalLibrary::instance()->setPlaylistFolder(playlistId, folderId);
                    });
        }

        QAction *exportAction = menu.addAction(QStringLiteral("Export as .m3u"));

        menu.addSeparator();
        QAction *deleteAction = menu.addAction(QStringLiteral("Delete playlist"));

        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == openAction) {
            emit openLocalPlaylistRequested(playlistId);
        } else if (chosen == exportAction) {
            exportM3uPlaylist(playlistId);
        } else if (chosen == deleteAction) {
            // No confirmation dialog: delete immediately.
            LocalLibrary::instance()->deletePlaylist(playlistId);
        }
        event->accept();
        return;
    }

    QFrame::contextMenuEvent(event);
}

void LibrarySidebar::applyFilterState()
{


    if (auto *chip = qobject_cast<QPushButton *>(sender()); chip && chip->isChecked()) {
        for (QPushButton *other : {m_playlistsChip, m_artistsChip, m_albumsChip, m_podcastsChip}) {
            if (other != chip)
                other->setChecked(false);
        }
    }
    rebuildList();
}

void LibrarySidebar::rebuildList()
{
    if (!m_list)
        return;

    QStringList kinds;
    if (m_playlistsChip->isChecked())


        kinds << QStringLiteral("playlist") << QStringLiteral("liked")
              << QStringLiteral("spotify-liked") << QStringLiteral("spotify")
              << QStringLiteral("youtube-liked")
              << QStringLiteral("saved-playlist") << QStringLiteral("local-playlist")
              << QStringLiteral("local-folder");
    if (m_artistsChip->isChecked())
        kinds << QStringLiteral("artist") << QStringLiteral("saved-artist");
    if (m_albumsChip->isChecked())
        kinds << QStringLiteral("album") << QStringLiteral("saved-album");
    if (m_podcastsChip->isChecked())
        kinds << QStringLiteral("podcast");

    const QString search = m_search ? m_search->text().trimmed() : QString();
    QVector<ItemData> filtered;
    for (const ItemData &item : m_items) {
        if (!kinds.isEmpty() && !kinds.contains(item.kind))
            continue;
        if (item.kind == QLatin1String("local-playlist") && item.folderId > 0
            && search.isEmpty() && !m_expandedFolders.contains(item.folderId))
            continue;
        if (!search.isEmpty()
            && !item.title.contains(search, Qt::CaseInsensitive)
            && !item.subtitle.contains(search, Qt::CaseInsensitive))
            continue;
        filtered.append(item);
    }

    // Folder children stay directly after their folder: only top-level
    // entries (including children whose folder is filtered out) are sorted.
    QSet<int> shownFolders;
    for (const ItemData &item : filtered) {
        if (item.kind == QLatin1String("local-folder"))
            shownFolders.insert(item.folderId);
    }
    QVector<ItemData> topLevel;
    QHash<int, QVector<ItemData>> folderChildren;
    for (const ItemData &item : filtered) {
        if (item.kind == QLatin1String("local-playlist") && shownFolders.contains(item.folderId))
            folderChildren[item.folderId].append(item);
        else
            topLevel.append(item);
    }

    const int sortIndex = m_sort ? m_sort->currentIndex() : 0;
    const auto byTitle = [](const ItemData &a, const ItemData &b) {
        return a.title.localeAwareCompare(b.title) < 0;
    };
    std::stable_sort(topLevel.begin(), topLevel.end(),
                     [sortIndex, &byTitle](const ItemData &a, const ItemData &b) {
        if (a.pinned != b.pinned)
            return a.pinned;
        if (sortIndex == 2)
            return byTitle(a, b);
        return false;
    });
    if (sortIndex == 1) {
        QVector<ItemData> pinned;
        QVector<ItemData> rest;
        for (const ItemData &item : topLevel)
            (item.pinned ? pinned : rest).append(item);
        std::reverse(rest.begin(), rest.end());
        topLevel = pinned + rest;
    }

    filtered.clear();
    for (const ItemData &item : topLevel) {
        filtered.append(item);
        if (item.kind != QLatin1String("local-folder"))
            continue;
        QVector<ItemData> children = folderChildren.value(item.folderId);
        if (sortIndex == 2)
            std::stable_sort(children.begin(), children.end(), byTitle);
        else if (sortIndex == 1)
            std::reverse(children.begin(), children.end());
        filtered += children;
    }

    m_list->clear();
    for (const ItemData &item : filtered) {
        auto *listItem = new QListWidgetItem(m_list);
        listItem->setData(TitleRole, item.title);
        listItem->setData(SubtitleRole, item.subtitle);
        listItem->setData(CoverKeyRole, item.coverKey);
        listItem->setData(Color1Role, item.color1);
        listItem->setData(Color2Role, item.color2);
        listItem->setData(PinRole, item.pinned);
        listItem->setData(CircularRole, item.circular);
        listItem->setData(KindRole, item.kind);
        listItem->setData(IdRole, item.id);
        listItem->setData(RemoteIdRole, item.remoteId);
        listItem->setData(FolderIdRole, item.folderId);
        listItem->setSizeHint(QSize(0, 56));
        listItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    }
}

void LibrarySidebar::removeSavedItemsOfKind(const QString &kind)
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == kind)
            m_items.removeAt(i);
    }
}

void LibrarySidebar::setSavedAlbums(const QVector<moodify::SavedAlbum> &albums)
{
    m_savedAlbums = albums;
    removeSavedItemsOfKind(QStringLiteral("saved-album"));
    for (const moodify::SavedAlbum &album : std::as_const(m_savedAlbums)) {
        const uint seed = uint(qHash(album.title + album.artist));
        ItemData item;
        item.title = album.title;
        item.subtitle = album.artist.isEmpty()
            ? QStringLiteral("Album")
            : QStringLiteral("Album • %1").arg(album.artist);
        item.coverKey = album.title;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-album");
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSavedArtists(const QStringList &artists)
{
    m_savedArtists = artists;
    removeSavedItemsOfKind(QStringLiteral("saved-artist"));
    for (const QString &name : std::as_const(m_savedArtists)) {
        const uint seed = uint(qHash(name));
        ItemData item;
        item.title = name;
        item.subtitle = QStringLiteral("Artist");
        item.coverKey = name;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-artist");
        item.circular = true;
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSavedPlaylists(const QVector<moodify::SavedPlaylist> &playlists)
{
    m_savedPlaylists = playlists;
    removeSavedItemsOfKind(QStringLiteral("saved-playlist"));
    for (const moodify::SavedPlaylist &playlist : std::as_const(m_savedPlaylists)) {
        if (playlist.kind == QLatin1String("youtube") && playlist.id == QLatin1String("liked"))
            continue;
        const uint seed = uint(qHash(playlist.title));
        ItemData item;
        item.title = playlist.title;
        item.subtitle = playlist.kind == QLatin1String("spotify")
            ? QStringLiteral("Playlist • Spotify")
            : playlist.kind == QLatin1String("youtube")
                ? QStringLiteral("Playlist • YouTube")
                : QStringLiteral("Playlist");
        item.coverKey = playlist.title;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-playlist");
        item.remoteId = playlist.kind + QLatin1Char(':') + playlist.id;
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSpotifyLibrary(const QVector<RemotePlaylist> &playlists)
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const QString kind = m_items.at(i).kind;
        if (kind == QLatin1String("playlist") || kind == QLatin1String("spotify"))
            m_items.removeAt(i);
    }

    for (const RemotePlaylist &playlist : playlists) {
        const uint seed = uint(qHash(playlist.name));
        ItemData item;
        item.title = playlist.name;
        item.subtitle = playlist.trackCount > 0
            ? QStringLiteral("Playlist • %1 songs").arg(playlist.trackCount)
            : QStringLiteral("Playlist");
        if (!playlist.owner.isEmpty())
            item.subtitle += QStringLiteral(" • ") + playlist.owner;
        item.coverKey = playlist.name;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("spotify");
        item.remoteId = playlist.id;
        m_items.append(item);
        ArtworkCache::instance()->requestArtwork(playlist.name, playlist.imageUrl);
    }
    rebuildList();
}

void LibrarySidebar::setYouTubeLikedAvailable(bool available)
{
    if (m_youtubeAvailable == available)
        return;
    m_youtubeAvailable = available;

    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == QLatin1String("youtube-liked"))
            m_items.removeAt(i);
    }
    if (available) {
        ItemData item;
        item.title = QStringLiteral("Liked Videos");
        item.subtitle = QStringLiteral("YouTube");
        item.coverKey = QStringLiteral("Liked Videos");
        item.color1 = QColor("#DC2626");
        item.color2 = QColor("#7F1D1D");
        item.kind = QStringLiteral("youtube-liked");
        item.pinned = true;
        m_items.insert(qMin(1, m_items.size()), item);
    }
    rebuildList();
}

void LibrarySidebar::setSpotifyLikedAvailable(bool available)
{
    if (m_spotifyLikedAvailable == available)
        return;
    m_spotifyLikedAvailable = available;

    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == QLatin1String("spotify-liked"))
            m_items.removeAt(i);
    }
    if (available) {
        ItemData item;
        item.title = QStringLiteral("Spotify Liked Songs");
        item.subtitle = QStringLiteral("Spotify");
        item.coverKey = QStringLiteral("Spotify Liked Songs");
        item.color1 = QColor("#1DB954");
        item.color2 = QColor("#121212");
        item.kind = QStringLiteral("spotify-liked");
        item.pinned = true;
        // Right after the local Liked Songs entry (pinned group order:
        // local likes, Spotify likes, then everything else).
        int insertAt = 1;
        for (int i = 0; i < m_items.size(); ++i) {
            if (m_items.at(i).kind == QLatin1String("liked")) {
                insertAt = i + 1;
                break;
            }
        }
        m_items.insert(qMin(insertAt, m_items.size()), item);
    }
    rebuildList();
}

void LibrarySidebar::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;

    m_content->setVisible(!collapsed);
    m_rail->setVisible(collapsed);

    if (collapsed) {
        setMinimumWidth(72);
        setMaximumWidth(72);
    } else {
        setMinimumWidth(220);
        setMaximumWidth(420);
    }

    if (auto *splitter = qobject_cast<QSplitter *>(parentWidget())) {
        QList<int> sizes = splitter->sizes();
        if (!sizes.isEmpty()) {
            const int delta = (collapsed ? 72 : 300) - sizes.first();
            sizes[0] = collapsed ? 72 : 300;
            if (sizes.size() > 1)
                sizes[1] = qMax(200, sizes[1] - delta);
            splitter->setSizes(sizes);
        }
    }
}
