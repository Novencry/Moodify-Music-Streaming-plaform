#pragma once

// Internal widgets and item roles for LibrarySidebar. Not part of the
// app-facing API: the sidebar owns every instance.

#include "ArtworkCache.h"
#include "FlatMenu.h"
#include "Theme.h"

#include <QColor>
#include <QEnterEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QToolButton>
#include <QFont>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QPixmap>
#include <QPointer>
#include <QString>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>

namespace moodify::detail {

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
    FolderIdRole,
    KeyRole
};

class LibraryDelegate : public QStyledItemDelegate
{
public:
    explicit LibraryDelegate(moodify::ArtworkCache &artworkCache, QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
        , m_artworkCache(artworkCache)
    {
    }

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
            path.addRoundedRect(QRectF(pill), Theme::corner(16), Theme::corner(16));
            if (Theme::minimal()) {
                painter->fillPath(path, Theme::minimalRowFill(hovered, selected));
                painter->setPen(Qt::NoPen);
            } else if (Theme::darkMode()) {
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
            clip.addRoundedRect(QRectF(cover), Theme::corner(8), Theme::corner(8));
        painter->save();
        painter->setClipPath(clip);
        m_artworkCache.registerInterest(key, option.widget);
        painter->drawPixmap(cover, Theme::cover(key, c1, c2, 36));
        painter->restore();

        const int x = cover.right() + 12;
        const int width = pill.right() - x - 24;
        const QString titleText = index.data(TitleRole).toString();
        const QString subtitleText = index.data(SubtitleRole).toString();
        painter->setFont(Theme::font(13, QFont::DemiBold));
        painter->setPen(Theme::panelText(option.widget));
        painter->drawText(QRect(x, row.center().y() - Theme::scaled(17), width, Theme::scaled(19)),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(titleText, Qt::ElideRight, width));
        painter->setFont(Theme::font(11));
        painter->setPen(Theme::panelMuted(option.widget));
        painter->drawText(QRect(x, row.center().y() + Theme::scaled(3), width, Theme::scaled(16)),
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
        return QSize(0, Theme::scaled(56));
    }

private:
    moodify::ArtworkCache &m_artworkCache;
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
        setFixedHeight(Theme::minimal() ? FlatMenu::rowHeight(!subtitle.isEmpty())
                                        : Theme::scaled(subtitle.isEmpty() ? 44 : 52));
        setAccessibleName(title);
        m_icon = Theme::minimal() ? FlatMenu::icon(iconName)
                                  : Theme::iconPixmap(iconName, iconColor, 17);
    }

    std::function<void()> onActivated;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (Theme::minimal()) {
            FlatMenu::paintRow(painter, rect(), {m_icon, m_title, m_subtitle, {}, false, m_hover});
            return;
        }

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
        const int titleY = m_subtitle.isEmpty() ? height() / 2 - Theme::scaled(9) : height() / 2 - Theme::scaled(15);

        const QFont titleFont = Theme::font(14, QFont::DemiBold);
        painter.setFont(titleFont);
        painter.setPen(dark ? Theme::text() : QColor(0x1D, 0x1D, 0x1F));
        const int badgeReserve = m_badge.isEmpty() ? 0 : 64;
        const QString shownTitle = QFontMetrics(titleFont).elidedText(
            m_title, Qt::ElideRight, qMax(10, textW - badgeReserve));
        const int titleAdvance = QFontMetrics(titleFont).horizontalAdvance(shownTitle);
        painter.drawText(QRect(textX, titleY, textW, Theme::scaled(18)), Qt::AlignLeft | Qt::AlignVCenter,
                         shownTitle);

        if (!m_badge.isEmpty()) {
            painter.setFont(Theme::font(10, QFont::Bold));
            const int badgeW = QFontMetrics(painter.font()).horizontalAdvance(m_badge) + 16;
            const QRect badge(textX + titleAdvance + 8, titleY + 1, badgeW, Theme::scaled(18));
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
            painter.drawText(QRect(textX, height() / 2 + Theme::scaled(3), textW, Theme::scaled(16)),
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
inline QPixmap frostedGlassCapture(const QPixmap &src)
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
        if (Theme::minimal()) {
            m_layout->setContentsMargins(FlatMenu::kMargin, FlatMenu::kMargin,
                                         FlatMenu::kMargin, FlatMenu::kMargin);
            m_layout->setSpacing(0);
            return;
        }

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
        expandBtn->setToolTip(tr("Create playlist"));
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
        if (Theme::minimal()) {
            FlatMenu::paintSurface(painter, rect());
            return;
        }
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), Theme::corner(kCreateMenuRadius),
                            Theme::corner(kCreateMenuRadius));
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
inline SpotifyLinkKind parseSpotifyLink(const QString &text, QString *id)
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

} // namespace moodify::detail