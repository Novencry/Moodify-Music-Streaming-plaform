#include "NowPlayingPanel.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Backend.h"
#include "NowPlayingSource.h"
#include "Player.h"
#include "CoverWidget.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "SegmentButton.h"
#include "SegmentedTrack.h"
#include "Theme.h"
#include "TrackMenu.h"
#include "TrackRowWidget.h"
#include "WrapLabel.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <QVideoSink>


using namespace moodify;

// Fades the previous cover (or the placeholder shown while the real artwork
// loads) out over the new one, so a track change never snaps.
class CoverFadeOverlay final : public QWidget
{
public:
    explicit CoverFadeOverlay(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
        m_animation = new QVariantAnimation(this);
        m_animation->setStartValue(1.0);
        m_animation->setEndValue(0.0);
        m_animation->setDuration(320);
        m_animation->setEasingCurve(Theme::easeOutQuint());
        connect(m_animation, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value) {
                    m_opacity = value.toReal();
                    update();
                });
        connect(m_animation, &QVariantAnimation::finished, this, [this] {
            hide();
            m_snapshot = QPixmap();
        });
    }

    void fadeOutFrom(const QPixmap &snapshot, int cornerRadius)
    {
        m_snapshot = snapshot;
        m_radius = cornerRadius;
        m_opacity = 1.0;
        setGeometry(parentWidget()->rect());
        raise();
        show();
        m_animation->stop();
        m_animation->start();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (m_snapshot.isNull())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), Theme::corner(m_radius), Theme::corner(m_radius));
        painter.setClipPath(clip);
        painter.setOpacity(m_opacity);
        painter.drawPixmap(rect(), m_snapshot);
    }

private:
    QVariantAnimation *m_animation = nullptr;
    QPixmap m_snapshot;
    qreal m_opacity = 1.0;
    int m_radius = 8;
};

namespace {

enum QueueRole {
    QueueTrackRole = Qt::UserRole + 1,
    QueueHeaderRole,
    QueueCurrentRole,
    QueueIndexRole
};



inline QRect queueRemoveRect(const QRect &itemRect)
{
    const QRect row = itemRect.adjusted(6, 1, -6, -1);
    return QRect(row.right() - 28, row.center().y() - 11, 22, 22);
}

class QueueDelegate : public QStyledItemDelegate
{
public:
    explicit QueueDelegate(moodify::ArtworkCache &artworkCache, QObject *parent = nullptr)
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

        const QRect row = option.rect.adjusted(6, 1, -6, -1);
        if (index.data(QueueHeaderRole).toBool()) {
            painter->setFont(Theme::font(11, QFont::Bold));
            painter->setPen(Theme::muted());
            painter->drawText(row.adjusted(4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                              index.data(Qt::DisplayRole).toString().toUpper());
            painter->restore();
            return;
        }

        const Track track = index.data(QueueTrackRole).value<Track>();
        if (track.title.isEmpty()) {
            painter->restore();
            return;
        }
        const bool current = index.data(QueueCurrentRole).toBool();
        if (option.state & QStyle::State_MouseOver) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(Theme::minimal() ? Theme::minimalRowFill(true, false) : QColor(0, 0, 0, 10));
            painter->drawRoundedRect(QRectF(row), Theme::corner(16), Theme::corner(16));
        }

        const QRect cover(row.left() + 4, row.center().y() - 20, 40, 40);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(cover), Theme::corner(8), Theme::corner(8));
        painter->save();
        painter->setClipPath(clip);
        m_artworkCache.registerInterest(
            moodify::ArtworkCache::keyFor(track), option.widget);
        painter->drawPixmap(cover, Theme::coverFor(track, 40));
        painter->restore();

        const int x = cover.right() + 10;
        const int width = row.right() - x - 28;
        painter->setFont(Theme::font(12, QFont::DemiBold));
        painter->setPen(current ? Theme::green() : Theme::text());
        painter->drawText(QRect(x, row.top() + 8, width, 18), Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(track.title, Qt::ElideRight, width));
        painter->setFont(Theme::font(10));
        painter->setPen(Theme::muted());
        painter->drawText(QRect(x, row.top() + 27, width, 16), Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(track.artist, Qt::ElideRight, width));

        if (current) {
            const QPixmap play = Theme::iconPixmap(QStringLiteral("play"), Theme::green(), 12);
            painter->drawPixmap(row.right() - 20, row.center().y() - 6, play);
        } else if (option.state & QStyle::State_MouseOver) {
            const QRect removeRect = queueRemoveRect(option.rect);
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(0, 0, 0, 22));
            painter->drawRoundedRect(QRectF(removeRect), 11, 11);
            const QPixmap close = Theme::iconPixmap(QStringLiteral("close"), Theme::muted(), 12);
            painter->drawPixmap(removeRect.center() - close.rect().center(), close);
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        Q_UNUSED(option)
        return QSize(0, index.data(QueueHeaderRole).toBool() ? 32 : 56);
    }

private:
    moodify::ArtworkCache &m_artworkCache;
};

}


VideoSurfaceWidget::VideoSurfaceWidget(QWidget *parent)
    : QWidget(parent)
{
    Theme::roundClip(this, Theme::kMediaRadius);
}

void VideoSurfaceWidget::setFrame(const QVideoFrame &frame)
{
    m_frame = frame;
    m_imageDirty = true;
    // While hidden (queue tab / collapsed panel / audio-only), keep
    // only the latest frame reference; the QImage conversion happens
    // once on the next visible paint instead of per sink frame.
    if (isVisible())
        update();
}

void VideoSurfaceWidget::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (m_frame.isValid()) {
        if (m_imageDirty) {
            m_image = m_frame.toImage();
            m_imageDirty = false;
        }
        if (!m_image.isNull()) {
            const QSize scaledSize = m_image.size().scaled(rect().size(), Qt::KeepAspectRatio);
            const QPoint origin((width() - scaledSize.width()) / 2,
                                (height() - scaledSize.height()) / 2);
            painter.drawImage(QRect(origin, scaledSize), m_image);
        }
    }
    QWidget::paintEvent(event);
}

NowPlayingPanel::NowPlayingPanel(moodify::AppContext &context, QWidget *parent)
    : QFrame(parent)
    , m_context(context)
{
    setObjectName(QStringLiteral("RightPanel"));
    setMinimumWidth(290);
    setMaximumWidth(420);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    auto *segmented = new SegmentedTrack(this);
    // Not "Segmented": see PlaylistPage.cpp (QSS square frame issue).
    segmented->setObjectName(QStringLiteral("SegmentedTrack"));
    segmented->setFixedHeight(36);
    auto *segLayout = new QHBoxLayout(segmented);
    segLayout->setContentsMargins(3, 3, 3, 3);
    segLayout->setSpacing(3);
    m_nowPlayingButton = new SegmentButton(tr("Now playing"), segmented);
    m_nowPlayingButton->setObjectName(QStringLiteral("Segment"));
    m_nowPlayingButton->setCheckable(true);
    m_queueButton = new SegmentButton(tr("Queue"), segmented);
    m_queueButton->setObjectName(QStringLiteral("Segment"));
    m_queueButton->setCheckable(true);
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(m_nowPlayingButton, 0);
    group->addButton(m_queueButton, 1);
    m_nowPlayingButton->setChecked(true);
    segLayout->addWidget(m_nowPlayingButton, 1);
    segLayout->addWidget(m_queueButton, 1);
    layout->addWidget(segmented);

    m_stack = new QStackedWidget(this);
    buildNowPlayingView();
    // The Queue page is built lazily on first show (see showQueueView):
    // it is hidden at startup, so building it here only delays first paint.
    layout->addWidget(m_stack, 1);

    connect(m_nowPlayingButton, &QPushButton::toggled, this, [this](bool checked) {
        if (checked)
            m_stack->setCurrentIndex(0);
    });
    connect(m_queueButton, &QPushButton::toggled, this, [this](bool checked) {
        if (checked) {
            ensureQueueView();
            m_stack->setCurrentIndex(1);
        }
    });

    PlayerController *player = &m_context.playerController;
    followNowPlaying(m_context, this, {[this](const Track &track) { updateTrack(track); }, {}, {}});
    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (key != m_pendingArtworkKey)
                    return;
                m_pendingArtworkKey.clear();
                if (m_cover->isVisible() && !m_placeholderCover.isNull())
                    m_coverFadeOverlay->fadeOutFrom(m_placeholderCover, Theme::kMediaRadius);
                m_cover->update();
            });
    connect(player, &PlayerController::videoModeChanged, this, [this](bool active) {
        if (m_videoContainer)
            m_videoContainer->setVisible(active);
        if (m_videoTitle)
            m_videoTitle->setVisible(active);
        // Connect the video sink on first activation: creating the Player
        // here would bring its ~90 ms construction back to startup.
        if (active && !m_videoSinkConnected) {
            if (auto *sink = m_context.backend.player()->videoSink()) {
                connect(sink, &QVideoSink::videoFrameChanged, this,
                        [this](const QVideoFrame &frame) {
                            if (m_videoWidget)
                                m_videoWidget->setFrame(frame);
                        });
                m_videoSinkConnected = true;
            }
        }
    });
    connect(player, &PlayerController::queueChanged, this, &NowPlayingPanel::updateQueue);
    connect(player, &PlayerController::likedSongsChanged, this, [this] { updateNextUp(); });

    if (player->hasTrack()) {
        updateTrack(player->currentTrack());
    } else {
        m_title->setText(tr("Nothing playing"));
        m_artist->setText(tr("Pick a song to start listening"));
        m_bioCard->hide();
        m_creditsCard->hide();
        updateNextUp();
    }
    updateQueue();
}

void NowPlayingPanel::buildNowPlayingView()
{
    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(4, 4, 4, 12);
    layout->setSpacing(12);

    m_cover = new CoverWidget(m_context, content);
    m_cover->setFixedSize(240, 240);
    // Android player artwork radius (16dp); the fade overlay clips with
    // Theme::kMediaRadius, which carries the same value.
    m_cover->setCornerRadius(16);
    m_cover->setHoverPlayEnabled(true);
    connect(m_cover, &CoverWidget::clicked, this, [this] {
        m_context.playerController.togglePlay();
    });
    m_coverFadeOverlay = new CoverFadeOverlay(m_cover);
    layout->addWidget(m_cover, 0, Qt::AlignHCenter);

    m_title = new QLabel(content);
    m_title->setFont(Theme::font(20, QFont::Bold));
    m_title->setWordWrap(true);
    m_artist = new QLabel(content);
    m_artist->setObjectName(QStringLiteral("MutedLabel"));
    m_artist->setFont(Theme::font(13));
    layout->addWidget(m_title);
    layout->addWidget(m_artist);

    m_videoTitle = new QLabel(QStringLiteral("Music Video"), content);
    m_videoTitle->setFont(Theme::font(14, QFont::Bold));
    m_videoContainer = new QFrame(content);
    m_videoContainer->setObjectName(QStringLiteral("VideoFrame"));
    Theme::roundClip(m_videoContainer, Theme::kMediaRadius);
    auto *videoLayout = new QVBoxLayout(m_videoContainer);
    videoLayout->setContentsMargins(0, 0, 0, 0);
    videoLayout->setSpacing(0);
    m_videoWidget = new VideoSurfaceWidget(m_videoContainer);
    m_videoWidget->setFixedHeight(170);
    videoLayout->addWidget(m_videoWidget);
    layout->addWidget(m_videoTitle);
    layout->addWidget(m_videoContainer);
    m_videoTitle->setVisible(false);
    m_videoContainer->setVisible(false);

    auto *bioCard = new QFrame(content);
    m_bioCard = bioCard;
    bioCard->setObjectName(QStringLiteral("Card"));
    auto *bioLayout = new QVBoxLayout(bioCard);
    bioLayout->setContentsMargins(14, 12, 14, 12);
    bioLayout->setSpacing(6);
    auto *bioTitle = new QLabel(tr("About the artist"), bioCard);
    bioTitle->setFont(Theme::font(14, QFont::Bold));
    m_bio = new WrapLabel(bioCard);
    m_bio->setWordWrap(true);
    m_bio->setObjectName(QStringLiteral("MutedLabel"));
    m_bio->setFont(Theme::font(12));
    bioLayout->addWidget(bioTitle);
    bioLayout->addWidget(m_bio);
    layout->addWidget(bioCard);

    auto *creditsCard = new QFrame(content);
    m_creditsCard = creditsCard;
    creditsCard->setObjectName(QStringLiteral("Card"));
    auto *creditsLayout = new QVBoxLayout(creditsCard);
    creditsLayout->setContentsMargins(14, 12, 14, 12);
    creditsLayout->setSpacing(6);
    auto *creditsTitle = new QLabel(tr("Credits"), creditsCard);
    creditsTitle->setFont(Theme::font(14, QFont::Bold));
    m_credits = new WrapLabel(creditsCard);
    m_credits->setWordWrap(true);
    m_credits->setTextFormat(Qt::RichText);
    m_credits->setObjectName(QStringLiteral("MutedLabel"));
    m_credits->setFont(Theme::font(12));
    creditsLayout->addWidget(creditsTitle);
    creditsLayout->addWidget(m_credits);
    layout->addWidget(creditsCard);

    m_nextHeader = new QLabel(tr("Next in queue"), content);
    m_nextHeader->setFont(Theme::font(14, QFont::Bold));
    m_nextRow = new TrackRowWidget(m_context, content);
    m_nextRow->setMinimumHeight(56);
    connect(m_nextRow, &TrackRowWidget::playRequested, this, [this](const Track &track) {
        m_context.playerController.playTrack(track, m_context.playerController.queue());
    });
    layout->addWidget(m_nextHeader);
    layout->addWidget(m_nextRow);
    layout->addStretch(1);

    scroll->setWidget(content);
    m_stack->addWidget(scroll);
}

void NowPlayingPanel::buildQueueView()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(8);

    auto *header = new QHBoxLayout;
    auto *title = new QLabel(tr("Queue"), page);
    title->setFont(Theme::font(18, QFont::Bold));
    auto *clear = new QPushButton(QStringLiteral("Clear"), page);
    clear->setCursor(Qt::PointingHandCursor);
    header->addWidget(title);
    header->addStretch(1);
    header->addWidget(clear);
    layout->addLayout(header);

    m_queueList = new QListWidget(page);
    m_queueList->setItemDelegate(new QueueDelegate(m_context.artworkCache, m_queueList));
    m_queueList->setMouseTracking(true);
    m_queueList->viewport()->setMouseTracking(true);
    m_queueList->setDragDropMode(QAbstractItemView::InternalMove);
    m_queueList->setDefaultDropAction(Qt::MoveAction);
    m_queueList->setDragEnabled(true);
    m_queueList->setAcceptDrops(true);
    m_queueList->setDropIndicatorShown(true);
    m_queueList->setDragDropOverwriteMode(false);
    m_queueList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_queueList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_queueList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_queueList->viewport()->installEventFilter(this);
    m_queueList->installEventFilter(this);
    layout->addWidget(m_queueList, 1);

    connect(clear, &QPushButton::clicked, this, [this] {
        PlayerController *player = &m_context.playerController;
        if (player->hasTrack())
            player->setQueue({player->currentTrack()});
    });
    connect(m_queueList->model(), &QAbstractItemModel::rowsMoved, this,
            [this](const QModelIndex &, int start, int, const QModelIndex &, int row) {
                onQueueReordered(row > start ? row - 1 : row);
            });
    connect(m_queueList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        const QVariant value = item->data(QueueTrackRole);
        if (value.isValid())
            m_context.playerController.playTrack(value.value<Track>(),
                                                    m_context.playerController.queue());
    });
    connect(m_queueList, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &position) {
                QListWidgetItem *item = m_queueList->itemAt(position);
                if (!item)
                    return;
                const QVariant value = item->data(QueueTrackRole);
                if (value.isValid()) {
                    const bool current = item->data(QueueCurrentRole).toBool();
                    const int queueIndex = current ? -1 : item->data(QueueIndexRole).toInt();
                    TrackMenus::show(m_context, m_queueList, value.value<Track>(),
                                     m_queueList->viewport()->mapToGlobal(position), queueIndex);
                }
            });

    m_stack->addWidget(page);
}

void NowPlayingPanel::showNowPlayingView()
{
    m_nowPlayingButton->setChecked(true);
    m_stack->setCurrentIndex(0);
}

bool NowPlayingPanel::isQueueViewShown() const
{
    return isVisible() && m_queueButton && m_queueButton->isChecked();
}

void NowPlayingPanel::ensureQueueView()
{
    if (m_queueViewBuilt)
        return;
    m_queueViewBuilt = true;
    buildQueueView();
    updateQueue();
}

void NowPlayingPanel::showQueueView()
{
    ensureQueueView();
    m_queueButton->setChecked(true);
    m_stack->setCurrentIndex(1);
}

bool NowPlayingPanel::handleQueueRemoveClick(const QPoint &position)
{
    if (!m_queueList)
        return false;

    QListWidgetItem *item = m_queueList->itemAt(position);
    if (!item || !item->data(QueueTrackRole).isValid()
        || item->data(QueueCurrentRole).toBool())
        return false;
    if (!queueRemoveRect(m_queueList->visualItemRect(item)).contains(position))
        return false;

    const int queueIndex = item->data(QueueIndexRole).toInt();
    if (queueIndex < 0)
        return false;
    m_context.playerController.removeFromQueue(queueIndex);
    return true;
}

bool NowPlayingPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (m_queueList && watched == m_queueList->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<const QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton
                && handleQueueRemoveClick(mouse->position().toPoint()))
                return true;
        } else if (event->type() == QEvent::MouseMove) {
            const auto *mouse = static_cast<const QMouseEvent *>(event);
            if (mouse->buttons() == Qt::NoButton) {
                const QPoint position = mouse->position().toPoint();
                QListWidgetItem *item = m_queueList->itemAt(position);
                const bool overRemove = item && item->data(QueueTrackRole).isValid()
                    && !item->data(QueueCurrentRole).toBool()
                    && queueRemoveRect(m_queueList->visualItemRect(item)).contains(position);
                m_queueList->viewport()->setCursor(overRemove ? Qt::PointingHandCursor
                                                              : Qt::ArrowCursor);
            }
        }
    } else if (m_queueList && watched == m_queueList
               && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<const QKeyEvent *>(event);
        if (key->key() == Qt::Key_Delete) {
            if (QListWidgetItem *item = m_queueList->currentItem();
                item && item->data(QueueTrackRole).isValid()
                && !item->data(QueueCurrentRole).toBool()) {
                m_context.playerController.removeFromQueue(
                    item->data(QueueIndexRole).toInt());
                return true;
            }
        }
    }
    return QFrame::eventFilter(watched, event);
}

void NowPlayingPanel::updateTrack(const Track &track)
{
    m_title->setText(track.title);
    m_artist->setText(track.artist);
    const QPixmap outgoingCover = m_cover->isVisible() ? m_cover->grab() : QPixmap();
    m_cover->setCover(track.coverKey, track.color1, track.color2);
    if (!outgoingCover.isNull())
        m_coverFadeOverlay->fadeOutFrom(outgoingCover, Theme::kMediaRadius);

    const bool artworkPending = !track.coverKey.isEmpty()
        && m_context.artworkCache.artworkFor(track.coverKey, 16).isNull();
    m_pendingArtworkKey = artworkPending ? track.coverKey : QString();
    m_placeholderCover = artworkPending
        ? Theme::cover(track.coverKey, track.color1, track.color2, 240)
        : QPixmap();

    const ArtistInfo *artist = m_context.sampleData.artistByName(track.artist);
    m_bioCard->setVisible(artist && !artist->bio.isEmpty());
    if (artist)
        m_bio->setText(artist->bio);

    // Only facts the track carries: writer/producer credits are not known.
    QStringList credits;
    const auto addCredit = [&credits](const QString &label, const QString &value) {
        if (!value.isEmpty())
            credits << QStringLiteral("<b>%1</b> %2").arg(label.toHtmlEscaped(), value.toHtmlEscaped());
    };
    addCredit(tr("Artist"), track.artist);
    addCredit(tr("Album"), track.album);
    if (track.durationSec > 0)
        addCredit(tr("Length"), formatDuration(track.durationSec));
    m_credits->setText(QStringLiteral("<div style='line-height:150%'>%1</div>")
                           .arg(credits.join(QStringLiteral("<br>"))));
    m_creditsCard->setVisible(!credits.isEmpty());

    updateNextUp();
    updateQueue();
}

Track NowPlayingPanel::nextTrack() const
{
    PlayerController *player = &m_context.playerController;
    const QVector<Track> &queue = player->queue();
    for (int i = 0; i < queue.size(); ++i) {
        if (queue.at(i) == player->currentTrack()) {
            if (i + 1 < queue.size())
                return queue.at(i + 1);
            return {};
        }
    }
    return {};
}

void NowPlayingPanel::updateNextUp()
{
    const Track next = nextTrack();
    const bool hasNext = !next.title.isEmpty();
    m_nextHeader->setVisible(hasNext);
    m_nextRow->setVisible(hasNext);
    if (hasNext)
        m_nextRow->setTrack(next, -1, true, false);
}

void NowPlayingPanel::updateQueue()
{
    if (!m_queueList || m_rebuildingQueue)
        return;

    m_rebuildingQueue = true;
    m_queueList->clear();
    PlayerController *player = &m_context.playerController;

    auto addHeader = [this](const QString &text) {
        auto *item = new QListWidgetItem(text, m_queueList);
        item->setData(QueueHeaderRole, true);
        item->setFlags(Qt::ItemIsEnabled);
        item->setSizeHint(QSize(0, 32));
    };
    auto addTrack = [this](const Track &track, bool current, int queueIndex) {
        auto *item = new QListWidgetItem(m_queueList);
        item->setData(QueueTrackRole, QVariant::fromValue(track));
        item->setData(QueueCurrentRole, current);
        item->setData(QueueIndexRole, queueIndex);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        item->setSizeHint(QSize(0, 56));
    };

    const QVector<Track> &queue = player->queue();
    for (const Track &track : queue)
        m_context.artworkCache.requestArtwork(track);
    int currentIndex = player->hasTrack() ? player->currentIndex() : -1;
    if (currentIndex < 0 || currentIndex >= queue.size()) {
        currentIndex = -1;
        for (int i = 0; i < queue.size(); ++i) {
            if (player->hasTrack() && queue.at(i) == player->currentTrack()) {
                currentIndex = i;
                break;
            }
        }
    }

    if (player->hasTrack()) {
        addHeader(tr("Now playing"));
        addTrack(player->currentTrack(), true, currentIndex);
    }

    QVector<int> upcomingIndexes;
    const int firstUpcoming = currentIndex >= 0 ? currentIndex + 1 : 0;
    for (int i = firstUpcoming; i < queue.size(); ++i)
        upcomingIndexes.append(i);

    if (!upcomingIndexes.isEmpty()) {
        addHeader(tr("Next in queue"));
        const int immediate = qMin(5, upcomingIndexes.size());
        for (int i = 0; i < immediate; ++i) {
            const int queueIndex = upcomingIndexes.at(i);
            addTrack(queue.at(queueIndex), false, queueIndex);
        }
        if (upcomingIndexes.size() > immediate) {
            addHeader(tr("Next from: Your Library"));
            for (int i = immediate; i < upcomingIndexes.size(); ++i) {
                const int queueIndex = upcomingIndexes.at(i);
                addTrack(queue.at(queueIndex), false, queueIndex);
            }
        }
    }

    m_rebuildingQueue = false;
}

void NowPlayingPanel::onQueueReordered(int movedRow)
{
    if (m_rebuildingQueue || !m_queueList)
        return;

    const auto queueIndexAt = [this](int row) {
        const QListWidgetItem *item = m_queueList->item(row);
        return item && item->data(QueueTrackRole).isValid() ? item->data(QueueIndexRole).toInt()
                                                            : -1;
    };
    const auto nearestTrackIndex = [&](int step) {
        for (int row = movedRow + step; row >= 0 && row < m_queueList->count(); row += step) {
            const int index = queueIndexAt(row);
            if (index >= 0)
                return index;
        }
        return -1;
    };

    const int from = queueIndexAt(movedRow);
    const int below = nearestTrackIndex(1);
    const int above = nearestTrackIndex(-1);

    m_rebuildingQueue = true;
    if (from >= 0 && below >= 0)
        m_context.playerController.moveInQueue(from, below > from ? below - 1 : below);
    else if (from >= 0 && above >= 0)
        m_context.playerController.moveInQueue(from, above < from ? above + 1 : above);
    m_rebuildingQueue = false;

    // Rows keep their old queue indexes after the drop; rebuild once the drop
    // has finished so Delete and the remove button address the right entry.
    QMetaObject::invokeMethod(this, [this] { updateQueue(); }, Qt::QueuedConnection);
}
