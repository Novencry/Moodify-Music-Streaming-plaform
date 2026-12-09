#include "LyricsPage.h"

#include "ArtworkCache.h"
#include "Backend.h"
#include "CoverWidget.h"
#include "LyricsClient.h"
#include "LyricaClient.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "Theme.h"
#include "WaveLoader.h"

#include <QEnterEvent>
#include <QGraphicsOpacityEffect>
#include <QKeyEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QRadialGradient>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSettings>
#include <QScrollBar>
#include <QShowEvent>
#include <QHideEvent>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>


using namespace moodify;
static QString cleanedTitle(const QString &title);
static QString cleanedArtist(const QString &artist);

static QColor withAlpha(const QColor &color, int alpha)
{
    QColor result = color;
    result.setAlpha(alpha);
    return result;
}



class LyricLine : public QWidget
{
public:
    LyricLine(const QString &text, std::function<void()> onClick, QWidget *parent)
        : QWidget(parent)
        , m_text(text)
        , m_onClick(std::move(onClick))
    {
        if (m_onClick)
            setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setColor(QColor(0, 0, 0, 150));
    }

    void setAlignment(Qt::Alignment alignment) { m_alignment = alignment; }
    void setColor(const QColor &color)
    {
        m_color = color;
        update();
    }
    void setHoverColor(const QColor &color) { m_hoverColor = color; }
    void setEmphasis(qreal emphasis)
    {
        m_emphasis = emphasis;
        update();
    }
    void setEntrance(qreal entrance)
    {
        m_entrance = entrance;
        update();
    }
    void setKaraoke(bool karaoke)
    {
        m_karaoke = karaoke;
        update();
    }
    int textSize() const { return m_text.simplified().size(); }

    void setWordProgress(qreal progress)
    {
        const qreal bounded = qBound(0.0, progress, 1.0);
        // Skip repaint only when the fill has moved by a negligible
        // fraction of a character (the word timer fires at 60 Hz).
        // The previous half-character threshold visibly delayed the
        // fill on short lines: a 4-char line over 4 s showed no
        // progress at all for its first half second.
        if (qAbs(bounded - m_wordProgress) * qMax(1, m_text.size()) < 0.08)
            return;
        m_wordProgress = bounded;
        update();
    }
    void setXOffset(int offset)
    {
        m_xOffset = offset;
        update();
    }



    void setBaseFontSize(int pixelSize)
    {
        m_pixelSize = pixelSize;
        updateGeometry();
        update();
    }
    // No blur effect: dynamically installing/removing a
    // QGraphicsBlurEffect on scroll-area line widgets crashed
    // (access violation in QtCore) during playback, and a permanently
    // installed effect forces an offscreen render of every line on
    // every repaint. Distance is conveyed by alpha dimming instead
    // (see LyricsPage::applyLineStyle). Kept as a no-op for call-site
    // compatibility.
    void setBlurRadius(qreal radius)
    {
        m_blurRadius = radius;
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override
    {
        if (m_hfwWidth == width && m_hfwPixelSize == m_pixelSize)
            return m_hfwResult;

        QFont metricsFont = font();
        metricsFont.setPixelSize(m_pixelSize);
        const QFontMetrics metrics(metricsFont);
        const int textHeight = metrics.boundingRect(QRect(0, 0, qMax(60, width), 10000),
                                                    Qt::TextWordWrap, m_text).height();
        m_hfwWidth = width;
        m_hfwPixelSize = m_pixelSize;
        // Generous vertical padding: the active line renders up to 5%
        // larger than this base size, and ascenders/descenders of
        // wrapped lines need headroom or they clip into the line above.
        m_hfwResult = textHeight + qMax(18, int(m_pixelSize * 0.42));
        return m_hfwResult;
    }
    QSize sizeHint() const override { return QSize(820, heightForWidth(820)); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QFont lineFont = font();
        lineFont.setPixelSize(qMax(8, int(m_pixelSize * (1.0 + 0.05 * m_emphasis))));
        painter.setFont(lineFont);
        painter.setOpacity(0.10 + 0.90 * m_entrance);
        painter.translate(0, (1.0 - m_entrance) * 14.0);
        const int insetY = int(m_pixelSize * 0.21);
        const QRect textRect = rect().adjusted(2 + m_xOffset, insetY, -2 + m_xOffset, -insetY);
        if (!m_karaoke) {
            painter.setPen(m_hover ? m_hoverColor : m_color);
            painter.drawText(textRect, Qt::TextWordWrap | m_alignment, m_text);
            return;
        }




        const QFontMetrics metrics(lineFont);
        if (!ensureAtoms(metrics, lineFont.pixelSize(), textRect.width()))
            return;
        const QVector<Atom> &atoms = m_atoms;
        const int spaceWidth = m_atomsSpaceWidth;

        const QColor litColor = m_hover ? m_hoverColor : m_color;
        // ivLyrics karaoke: unfilled glyphs sit at half strength and the
        // fill sweeps to full active colour as the line is sung.
        const int unlitAlpha = int(litColor.alpha() * 0.5);
        const qreal globalChar = m_wordProgress * m_atomsSimplifiedSize;

        int atomIndex = 0;
        int y = textRect.top() + metrics.ascent();
        while (atomIndex < atoms.size()) {
            int lineEnd = atomIndex;
            int lineWidth = 0;
            while (lineEnd < atoms.size()) {
                const int add = atoms.at(lineEnd).width
                                + (lineEnd > atomIndex && atoms.at(lineEnd).spaceBefore
                                       ? spaceWidth
                                       : 0);
                if (lineEnd > atomIndex && lineWidth + add > textRect.width())
                    break;
                lineWidth += add;
                ++lineEnd;
            }

            int x = textRect.left();
            if (m_alignment & Qt::AlignHCenter)
                x += (textRect.width() - lineWidth) / 2;
            else if (m_alignment & Qt::AlignRight)
                x += textRect.width() - lineWidth;

            for (int i = atomIndex; i < lineEnd; ++i) {
                if (i > atomIndex && atoms.at(i).spaceBefore)
                    x += spaceWidth;
                const Atom &atom = atoms.at(i);
                const qreal frac = atom.text.isEmpty()
                                       ? 1.0
                                       : qBound(0.0, (globalChar - atom.startChar)
                                                         / atom.text.size(),
                                                1.0);
                QColor color = litColor;
                color.setAlpha(int(unlitAlpha + (litColor.alpha() - unlitAlpha) * frac));
                painter.setPen(color);
                painter.drawText(QPoint(x, y), atom.text);
                x += atom.width;
            }
            atomIndex = lineEnd;
            y += metrics.lineSpacing();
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
        if (event->button() == Qt::LeftButton && m_onClick)
            m_onClick();
        QWidget::mouseReleaseEvent(event);
    }

private:
    struct Atom {
        QString text;
        int startChar = 0;
        bool spaceBefore = false;
        int width = 0;
    };

    // Karaoke layout cache: word atoms + measured widths depend only on
    // (text, font pixel size, available width), but emphasis animates
    // the pixel size, so the cache key includes it. Previously every
    // paint re-split and re-measured the whole line (O(n^2) on long
    // words) at word-timer rate.
    bool ensureAtoms(const QFontMetrics &metrics, int pixelSize, int textWidth)
    {
        if (m_atomsText == m_text && m_atomsPixelSize == pixelSize
            && m_atomsWidth == textWidth)
            return m_atomsSimplifiedSize > 0;

        m_atoms.clear();
        m_atomsText = m_text;
        m_atomsPixelSize = pixelSize;
        m_atomsWidth = textWidth;
        m_atomsSpaceWidth = metrics.horizontalAdvance(QLatin1Char(' '));

        const QString simplified = m_text.simplified();
        m_atomsSimplifiedSize = simplified.size();
        const QStringList words = simplified.split(QLatin1Char(' '), Qt::SkipEmptyParts);

        int charPos = 0;
        for (int wordIndex = 0; wordIndex < words.size(); ++wordIndex) {
            QString remaining = words.at(wordIndex);
            bool firstPiece = true;
            while (!remaining.isEmpty()) {
                int take = remaining.size();
                if (metrics.horizontalAdvance(remaining) > textWidth) {
                    take = 1;
                    while (take < remaining.size()
                           && metrics.horizontalAdvance(remaining.left(take + 1))
                                  <= textWidth)
                        ++take;
                }
                const QString piece = remaining.left(take);
                m_atoms.append({piece, charPos, firstPiece && wordIndex > 0,
                                metrics.horizontalAdvance(piece)});
                charPos += take;
                remaining = remaining.mid(take);
                firstPiece = false;
            }
            ++charPos;
        }
        return m_atomsSimplifiedSize > 0;
    }

    QString m_text;
    std::function<void()> m_onClick;
    QVector<Atom> m_atoms;
    QString m_atomsText;
    int m_atomsPixelSize = -1;
    int m_atomsWidth = -1;
    int m_atomsSpaceWidth = 0;
    int m_atomsSimplifiedSize = 0;
    mutable int m_hfwWidth = -1;
    mutable int m_hfwPixelSize = -1;
    mutable int m_hfwResult = 0;
    QColor m_color = QColor(0, 0, 0, 150);
    QColor m_hoverColor = QColor(0, 0, 0);
    qreal m_emphasis = 0.0;
    qreal m_entrance = 1.0;
    qreal m_wordProgress = 0.0;
    bool m_karaoke = false;
    int m_xOffset = 0;
    int m_pixelSize = 44;
    qreal m_blurRadius = 0.0;
    bool m_hover = false;
    Qt::Alignment m_alignment = Qt::AlignLeft;
};

LyricsPage::LyricsPage(QWidget *parent, bool embedded)
    : QWidget(parent)
    , m_embedded(embedded)
{
    // White text in both modes: the page paints its own dark artwork
    // backdrop (paintEvent), and the embedded instance sits on
    // FullscreenPlayer's backdrop.
    setAutoFillBackground(false);
    setFocusPolicy(Qt::StrongFocus);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Slim floating header (ivLyrics-style): cover thumb + track text on
    // the left, a translucent round close button on the right. It fades
    // out while idle and reappears on mouse movement (see pokeChrome()).
    m_header = new QWidget(this);
    auto *headerLayout = new QHBoxLayout(m_header);
    headerLayout->setContentsMargins(28, 16, 28, 6);
    headerLayout->setSpacing(12);
    m_coverThumb = new CoverWidget(m_header);
    m_coverThumb->setCornerRadius(8);
    m_coverThumb->setFixedSize(44, 44);
    headerLayout->addWidget(m_coverThumb);
    auto *textColumn = new QVBoxLayout;
    textColumn->setSpacing(1);
    // font-size in the stylesheet (not setFont): the app-wide
    // QWidget{font-size:13px} rule would otherwise override it.
    m_title = new QLabel(QStringLiteral("Lyrics"), m_header);
    m_title->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:19px; font-weight:800;"));
    m_artist = new QLabel(QStringLiteral("Play a song to see lyrics"), m_header);
    m_artist->setStyleSheet(QStringLiteral("color:rgba(255,255,255,185); font-size:12px;"));
    textColumn->addWidget(m_title);
    textColumn->addWidget(m_artist);
    headerLayout->addLayout(textColumn);
    headerLayout->addStretch(1);

    // Translate toggle (Lyrica): asks the server for same-timing
    // translated lines; the target language lives in
    // Settings → Developer → Lyrics. Refetches Lyrica only — the
    // fallback providers' result stays as the safety net.
    m_translateButton = new QToolButton(m_header);
    m_translateButton->setText(QStringLiteral("Translate"));
    m_translateButton->setCheckable(true);
    m_translateButton->setCursor(Qt::PointingHandCursor);
    m_translateButton->setFixedHeight(36);
    m_translateButton->setToolTip(QStringLiteral(
        "Translate lyrics with your Lyrica server (Settings → Developer → Lyrics)"));
    {
        LyricaClient *lyrica = Backend::instance()->lyrica();
        m_translateButton->setChecked(lyrica && lyrica->translate());
    }
    const auto translateStyle = [this](bool on) {
        return on
            ? QStringLiteral("QToolButton { border:none; border-radius:18px; padding:0 14px; "
                             "background:%1; color:#FFFFFF; font-weight:600; }")
                  .arg(Theme::green().name())
            : QStringLiteral("QToolButton { border:none; border-radius:18px; padding:0 14px; "
                             "background:rgba(255,255,255,28); color:#FFFFFF; }"
                             "QToolButton:hover { background:rgba(255,255,255,55); }");
    };
    m_translateButton->setStyleSheet(translateStyle(m_translateButton->isChecked()));
    headerLayout->addWidget(m_translateButton);
    connect(m_translateButton, &QToolButton::toggled, this,
            [this, translateStyle](bool on) {
                QSettings().setValue(QStringLiteral("moodify/lyrica/translate"), on);
                LyricaClient *lyrica = Backend::instance()->lyrica();
                if (lyrica)
                    lyrica->setTranslate(on);
                m_translateButton->setStyleSheet(translateStyle(on));
                pokeChrome();
                if (!m_track.title.isEmpty()
                    && QSettings().value(QStringLiteral("moodify/lyrica/enabled"), true).toBool()) {
                    m_lyricaResolved = false;
                    lyrica->fetch(m_queryArtist, m_queryTitle, m_track.album,
                                  m_track.durationSec, m_track.id);
                }
            });

    auto *closeButton = new QToolButton(m_header);
    closeButton->setIcon(Theme::icon(QStringLiteral("close"), Qt::white, 16));
    closeButton->setIconSize(QSize(16, 16));
    closeButton->setToolTip(QStringLiteral("Close lyrics"));
    closeButton->setCursor(Qt::PointingHandCursor);
    closeButton->setFixedSize(36, 36);
    closeButton->setAutoRaise(true);
    closeButton->setStyleSheet(QStringLiteral(
        "QToolButton { border:none; border-radius:18px; background:rgba(255,255,255,28); }"
        "QToolButton:hover { background:rgba(255,255,255,55); }"));
    headerLayout->addWidget(closeButton);
    connect(closeButton, &QToolButton::clicked, this, [this] { emit closeRequested(); });

    m_headerEffect = new QGraphicsOpacityEffect(m_header);
    m_header->setGraphicsEffect(m_headerEffect);
    m_chromeTimer = new QTimer(this);
    m_chromeTimer->setSingleShot(true);
    m_chromeTimer->setInterval(2600);
    connect(m_chromeTimer, &QTimer::timeout, this, [this] {
        if (!m_embedded)
            setChromeOpacity(0.0);
    });

    m_header->setVisible(!m_embedded);
    root->addWidget(m_header);

    // Backdrop plumbing (page mode): colour-blob drift timer, artwork
    // regeneration debounce, and the track-change crossfade.
    m_blobTimer = new QTimer(this);
    m_blobTimer->setInterval(50);
    connect(m_blobTimer, &QTimer::timeout, this, [this] { update(); });
    m_bgDebounce = new QTimer(this);
    m_bgDebounce->setSingleShot(true);
    m_bgDebounce->setInterval(120);
    connect(m_bgDebounce, &QTimer::timeout, this, [this] { refreshBackground(); });
    m_bgFadeAnim = new QVariantAnimation(this);
    m_bgFadeAnim->setStartValue(0.0);
    m_bgFadeAnim->setEndValue(1.0);
    m_bgFadeAnim->setDuration(480);
    m_bgFadeAnim->setEasingCurve(Theme::easeOutQuint());
    connect(m_bgFadeAnim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_bgFade = value.toReal();
                update();
            });

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // ivLyrics hides the scrollbar gutter entirely; auto-follow drives
    // the position and wheel scrolling still works without a visible bar.
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    m_scroll->viewport()->installEventFilter(this);

    m_container = new QWidget(m_scroll);
    m_container->setAutoFillBackground(false);
    auto *outer = new QHBoxLayout(m_container);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto *inner = new QWidget(m_container);



    inner->setMaximumWidth(m_embedded ? 820 : 880);

    inner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_layout = new QVBoxLayout(inner);
    m_layout->setContentsMargins(m_embedded ? 0 : 12, 40, 0, m_embedded ? 120 : 180);
    m_layout->setSpacing(24);
    if (m_embedded) {
        outer->addStretch(1);
        outer->addWidget(inner, 100);
        outer->addStretch(8);
    } else {
        outer->addStretch(1);
        outer->addWidget(inner, 100);
        outer->addStretch(1);
    }
    m_scroll->setWidget(m_container);
    root->addWidget(m_scroll, 1);

    m_scrollAnimation = new QPropertyAnimation(m_scroll->verticalScrollBar(), "value", this);
    m_scrollAnimation->setDuration(480);
    m_scrollAnimation->setEasingCurve(Theme::easeOutQuint());



    m_wordTimer = new QTimer(this);
    m_wordTimer->setInterval(16);
    m_wordTimer->setTimerType(Qt::PreciseTimer);
    connect(m_wordTimer, &QTimer::timeout, this, [this] {
        if (!m_playing || !m_hasTiming || m_activeLine < 0 || !isVisible())
            return;
        // Precise interlude starts (the position signal is coarser);
        // intros (active < 0) are covered by that signal instead.
        updateInterlude(estimatedPositionMs(), m_activeLine);
        updateWordProgress(estimatedPositionMs());
    });
    // Not started here: updateWordTimer() runs it only while visible,
    // playing, and timed lyrics are showing (see show/hide + playback
    // handlers below), instead of 62 wakeups/s forever.

    PlayerController *player = PlayerController::instance();
    connect(player, &PlayerController::positionMillisecondsChanged, this,
            [this](int positionMs, int) {
                m_basePositionMs = positionMs;
                m_positionClock.restart();
                if (!isVisible())
                    return; // line styles refresh on the next tick after show
                updateActiveLine(positionMs);
                updateWordProgress(positionMs);
            });
    connect(player, &PlayerController::playbackStateChanged, this, [this](bool playing) {
        if (!playing && m_playing)
            m_basePositionMs = estimatedPositionMs();
        m_playing = playing;
        if (playing)
            m_positionClock.restart();
        updateWordTimer();
    });
    connect(player, &PlayerController::trackChanged, this, &LyricsPage::setTrack);

    LyricsClient *lyrics = Backend::instance()->lyrics();
    connect(lyrics, &LyricsClient::lyricsReady, this,
            [this](const QString &artist, const QString &title, const QString &text,
                   LyricsClient::Format format, const QString &provider) {
                if (artist.compare(m_queryArtist, Qt::CaseInsensitive) != 0
                    || title.compare(m_queryTitle, Qt::CaseInsensitive) != 0)
                    return;
                const bool incomingSynced = format == LyricsClient::Format::Lrc
                    || format == LyricsClient::Format::Ttml;
                const bool currentSynced = m_hasFetched
                    && (m_fetchedFormat == int(LyricsClient::Format::Lrc)
                        || m_fetchedFormat == int(LyricsClient::Format::Ttml));
                if (currentSynced && !incomingSynced)
                    return;
                if (m_lyricaResolved && !incomingSynced)
                    return;
                applyLyrics(text, int(format), provider);
            });



    const auto onFetchFailed = [this](const QString &artist, const QString &title,
                                      const QString &) {
        if (artist.compare(m_queryArtist, Qt::CaseInsensitive) != 0
            || title.compare(m_queryTitle, Qt::CaseInsensitive) != 0)
            return;
        if (m_pendingFetches > 0)
            --m_pendingFetches;
        if (m_pendingFetches > 0 || m_hasFetched)
            return;
        buildLyrics();
        m_activeLine = -1;
        updateActiveLine(PlayerController::instance()->positionMilliseconds());
    };
    connect(lyrics, &LyricsClient::lyricsFailed, this, onFetchFailed);
    connect(Backend::instance()->lyrica(), &LyricaClient::lyricsFailed, this, onFetchFailed);

    connect(Backend::instance()->lyrica(), &LyricaClient::lyricsReady, this,
            [this](const QString &artist, const QString &title, const QString &text,
                   bool synced, const QString &provider) {
                if (artist.compare(m_queryArtist, Qt::CaseInsensitive) != 0
                    || title.compare(m_queryTitle, Qt::CaseInsensitive) != 0)
                    return;
                if (!synced && m_hasFetched
                    && (m_fetchedFormat == int(LyricsClient::Format::Lrc)
                        || m_fetchedFormat == int(LyricsClient::Format::Ttml)))
                    return;
                m_lyricaResolved = true;
                const QString label = provider.isEmpty()
                                          ? QStringLiteral("Lyrica")
                                          : QStringLiteral("Lyrica (%1)").arg(provider);
                applyLyrics(text,
                            synced ? int(LyricsClient::Format::Lrc)
                                   : int(LyricsClient::Format::Plain),
                            label);
            });




    connect(ArtworkCache::instance(), &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (!m_track.coverKey.isEmpty() && ArtworkCache::keyFor(m_track) == key) {
                    if (m_coverThumb)
                        m_coverThumb->setCover(m_track.coverKey, m_track.color1,
                                                m_track.color2);
                    if (!m_embedded)
                        refreshBackground();
                }
            });

    m_playing = player->isPlaying();
    m_basePositionMs = player->positionMilliseconds();
    if (m_playing)
        m_positionClock.restart();

    if (player->hasTrack())
        setTrack(player->currentTrack());
}

void LyricsPage::applyLyrics(const QString &text, int format, const QString &providerLabel)
{
    m_hasFetched = true;
    m_fetchedLyrics = text;
    m_fetchedFormat = format;
    if (m_artist && !m_track.artist.isEmpty())
        m_artist->setText(QStringLiteral("%1 • lyrics by %2").arg(m_track.artist, providerLabel));
    buildLyrics();
    m_activeLine = -1;
    m_basePositionMs = PlayerController::instance()->positionMilliseconds();
    m_positionClock.restart();
    updateActiveLine(m_basePositionMs);
    updateWordProgress(m_basePositionMs);
}

void LyricsPage::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && !m_embedded) {
        emit closeRequested();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void LyricsPage::setTrack(const Track &track)
{
    m_track = track;
    if (m_title)
        m_title->setText(track.title);
    if (m_artist)
        m_artist->setText(track.artist);

    if (m_coverThumb)
        m_coverThumb->setCover(track.coverKey, track.color1, track.color2);
    if (!m_embedded) {
        // The blurred-artwork backdrop + drifting colour blobs replace
        // the old flat pastel fill (see paintEvent/refreshBackground).
        if (m_bgDebounce)
            m_bgDebounce->start();
    }

    m_scroll->verticalScrollBar()->setValue(0);
    m_hasFetched = false;
    m_lyricaResolved = false;
    m_fetchedLyrics.clear();
    const bool lyricaEnabled =
        QSettings().value(QStringLiteral("moodify/lyrica/enabled"), true).toBool();
    m_pendingFetches = lyricaEnabled ? 2 : 1;
    buildLyrics();
    m_activeLine = -1;
    m_basePositionMs = PlayerController::instance()->positionMilliseconds();
    m_positionClock.restart();
    updateActiveLine(m_basePositionMs);
    updateWordProgress(m_basePositionMs);



    m_queryArtist = cleanedArtist(track.artist);
    m_queryTitle = cleanedTitle(track.title);
    Backend::instance()->lyrics()->fetch(m_queryArtist, m_queryTitle, track.album,
                                         track.durationSec, track.id);

    if (lyricaEnabled) {
        Backend::instance()->lyrica()->fetch(m_queryArtist, m_queryTitle, track.album,
                                             track.durationSec, track.id);
    }
}

static QString cleanedTitle(const QString &title)
{
    static const QRegularExpression noise(
        QStringLiteral("\\s*[\\(\\[][^\\)\\]]*(official|video|audio|lyric|visuali[sz]er|"
                       "remaster|performance|live|hd|hq|m/v|mv|color coded|explicit|"
                       "music video)[^\\)\\]]*[\\)\\]]"),
        QRegularExpression::CaseInsensitiveOption);
    Track probe;
    probe.title = title;
    QString cleaned = originalTrackTitle(probe);
    cleaned.remove(noise);
    cleaned.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return cleaned.trimmed();
}

static QString cleanedArtist(const QString &artist)
{
    QString cleaned = artist;
    cleaned.remove(QRegularExpression(QStringLiteral("\\s*-\\s*Topic$"),
                                      QRegularExpression::CaseInsensitiveOption));
    cleaned.remove(QRegularExpression(QStringLiteral("\\s*,\\s*VEVO$|VEVO$"),
                                     QRegularExpression::CaseInsensitiveOption));
    return cleaned.trimmed();
}

int LyricsPage::lyricFontSize() const
{
    // Responsive like ivLyrics' viewport-clamped lyric size: the column
    // is wide in fullscreen, so the embedded variant may grow larger.
    const int vw = m_scroll ? m_scroll->viewport()->width() : 0;
    if (vw <= 0)
        return m_embedded ? 52 : 44;
    return m_embedded ? qBound(32, vw / 16, 62) : qBound(30, vw / 24, 48);
}

int LyricsPage::estimatedPositionMs() const
{
    if (!m_playing || !m_positionClock.isValid())
        return m_basePositionMs;
    return m_basePositionMs + int(m_positionClock.elapsed());
}

// --- Word-timing helpers -------------------------------------------------
// Providers such as SimpMusic/BetterLyrics/LrcRed return TTML with
// per-word timings, and some LRC sources embed <mm:ss.xx> word tags.
// Both used to be stripped to plain text, leaving the karaoke fill to
// creep linearly toward the next line's start — visibly behind the
// vocals. These helpers recover the per-word start times so the fill
// can follow the actual words.

static int ttmlTimeToMs(const QString &raw)
{
    QString v = raw.trimmed();
    if (v.endsWith(QLatin1Char('s')))
        v.chop(1);
    if (v.isEmpty())
        return -1;
    const QStringList parts = v.split(QLatin1Char(':'));
    if (parts.size() > 3)
        return -1;
    qint64 totalMs = 0;
    for (int i = 0; i < parts.size(); ++i) {
        const bool isLast = i == parts.size() - 1;
        const QString &p = parts.at(i);
        if (!isLast) {
            bool ok = false;
            const int n = p.toInt(&ok);
            if (!ok || n < 0)
                return -1;
            const int unitMs = (parts.size() == 3 && i == 0) ? 3600000 : 60000;
            totalMs += qint64(n) * unitMs;
        } else {
            const int dot = p.indexOf(QLatin1Char('.'));
            bool ok = false;
            const int sec = (dot >= 0 ? p.left(dot) : p).toInt(&ok);
            if (!ok || sec < 0)
                return -1;
            int ms = 0;
            if (dot >= 0) {
                QString frac = p.mid(dot + 1);
                bool fracOk = !frac.isEmpty();
                for (const QChar c : frac)
                    if (!c.isDigit())
                        fracOk = false;
                if (!fracOk)
                    return -1;
                while (frac.size() < 3)
                    frac += QLatin1Char('0');
                ms = frac.left(3).toInt();
            }
            totalMs += qint64(sec) * 1000 + ms;
        }
    }
    return int(totalMs);
}

static QString decodeLyricEntities(QString s)
{
    s.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    s.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    s.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    s.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    s.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    s.replace(QStringLiteral("&#x27;"), QStringLiteral("'"));
    s.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return s;
}

// Appends one timed text segment to a normalized display string,
// recording its char offset. A separating space is inserted only
// where the source actually had whitespace (spaceHint = previous
// chunk ended with whitespace, or this chunk starts with it): TTML
// spans are whole words separated by spaces, while enhanced-LRC tags
// can split mid-word and must not gain spaces.
static void appendTimedSegment(QString &text, QVector<QPair<int, int>> &words,
                               const QString &rawSegment, int beginMs, bool spaceHint)
{
    static const QRegularExpression anyTag(QStringLiteral("<[^>]+>"));
    QString seg = rawSegment;
    seg.remove(anyTag);
    seg = decodeLyricEntities(seg).simplified();
    if (seg.isEmpty())
        return;
    const bool leadingWs = !rawSegment.isEmpty() && rawSegment.at(0).isSpace();
    if (!text.isEmpty() && (spaceHint || leadingWs))
        text += QLatin1Char(' ');
    if (beginMs >= 0)
        words.append({beginMs, text.size()});
    text += seg;
}

void LyricsPage::buildLyrics()
{
    if (m_scrollAnimation)
        m_scrollAnimation->stop();
    if (m_lineAnimation) {
        m_lineAnimation->stop();
        m_lineAnimation->deleteLater();
        m_lineAnimation = nullptr;
    }
    if (m_entranceAnimation) {
        m_entranceAnimation->stop();
        m_entranceAnimation->deleteLater();
        m_entranceAnimation = nullptr;
    }
    m_animatedLine = -1;
    // Detach the interlude loader before the clear loop below would
    // delete it along with the lines: it is reused across rebuilds
    // and reinserted by updateInterlude() when a gap qualifies.
    if (m_interludeLoader) {
        m_layout->removeWidget(m_interludeLoader);
        m_interludeLoader->hide();
    }
    m_inInterlude = false;
    m_interludeAfter = -1;
    while (QLayoutItem *item = m_layout->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
        delete item;
    }
    m_lines.clear();
    m_timestamps.clear();
    m_wordTimings.clear();
    m_lineEnds.clear();
    m_hasTiming = false;

    const int duration = qMax(60, m_track.durationSec);
    QStringList lines;
    QVector<int> timestamps;
    QVector<QVector<QPair<int, int>>> allWords;
    QVector<int> allEnds;

    if (m_hasFetched && !m_fetchedLyrics.trimmed().isEmpty()) {
        if (m_fetchedFormat == int(LyricsClient::Format::Lrc)) {
            static const QRegularExpression timeTag(
                QStringLiteral("\\[(\\d{1,2}):(\\d{2})(?:[.:](\\d{1,3}))?\\]"));
            static const QRegularExpression offsetTag(
                QStringLiteral("\\[offset:\\s*([+-]?\\d+)\\]"));
            int offsetMs = 0;
            if (const auto offsetMatch = offsetTag.match(m_fetchedLyrics);
                offsetMatch.hasMatch()) {
                offsetMs = offsetMatch.captured(1).toInt();
            }


            struct TimedEntry {
                int startMs;
                QString text;
                QVector<QPair<int, int>> words;
            };
            static const QRegularExpression wordTag(
                QStringLiteral("<(\\d{1,2}):(\\d{2})(?:[.:](\\d{1,3}))?>"));
            auto tagToMs = [&offsetMs](const QRegularExpressionMatch &m) {
                const int fraction = (m.captured(3) + QStringLiteral("00")).left(3).toInt();
                return qMax(0, m.captured(1).toInt() * 60000
                                   + m.captured(2).toInt() * 1000 + fraction - offsetMs);
            };
            QVector<TimedEntry> timed;
            for (const QString &raw : m_fetchedLyrics.split(QLatin1Char('\n'))) {
                QString text = raw;
                QVector<int> stamps;
                auto match = timeTag.match(text);
                while (match.hasMatch()) {
                    const int fraction = (match.captured(3) + QStringLiteral("00"))
                                             .left(3)
                                             .toInt();
                    stamps.append(match.captured(1).toInt() * 60000
                                  + match.captured(2).toInt() * 1000 + fraction);
                    text.remove(match.capturedStart(), match.capturedLength());
                    match = timeTag.match(text);
                }
                text = text.trimmed();
                if (stamps.isEmpty() || text.isEmpty())
                    continue;

                // Enhanced LRC: <mm:ss.xx> word tags carry per-word
                // timings. Rebuild the display text normalized (single
                // spaces, tags gone) while recording each word's offset.
                QString display = text;
                QVector<QPair<int, int>> words;
                if (wordTag.match(text).hasMatch()) {
                    QString rebuilt;
                    int pendingMs = -1;
                    int cursor = 0;
                    bool endedWithWs = false;
                    auto appendRaw = [&](const QString &raw, int beginMs) {
                        appendTimedSegment(rebuilt, words, raw, beginMs, endedWithWs);
                        if (!raw.isEmpty())
                            endedWithWs = raw.at(raw.size() - 1).isSpace();
                    };
                    auto wi = wordTag.globalMatch(text);
                    while (wi.hasNext()) {
                        const auto wm = wi.next();
                        appendRaw(text.mid(cursor, wm.capturedStart() - cursor), pendingMs);
                        pendingMs = tagToMs(wm);
                        cursor = wm.capturedEnd();
                    }
                    appendRaw(text.mid(cursor), pendingMs);
                    if (!rebuilt.isEmpty())
                        display = rebuilt;
                }

                for (int stamp : stamps) {
                    TimedEntry entry{qMax(0, stamp - offsetMs), display, words};
                    if (stamp != stamps.first()) {
                        const int delta = stamp - stamps.first();
                        for (auto &w : entry.words)
                            w.first += delta;
                    }
                    timed.append(entry);
                }
            }
            std::stable_sort(timed.begin(), timed.end(),
                             [](const TimedEntry &a, const TimedEntry &b) {
                                 return a.startMs < b.startMs;
                             });
            for (const auto &entry : timed) {
                lines.append(entry.text);
                timestamps.append(entry.startMs);
                allWords.append(entry.words);
                allEnds.append(0);
            }
            m_hasTiming = !timed.isEmpty();
        } else if (m_fetchedFormat == int(LyricsClient::Format::Ttml)) {
            // TTML (SimpMusic/BetterLyrics/LrcRed): <p> lines with
            // per-word <span> timings. Recover both instead of
            // stripping the tags into untimed plain text.
            struct TtmlLine {
                QString text;
                int startMs = -1;
                int endMs = 0;
                QVector<QPair<int, int>> words;
            };
            static const QRegularExpression pTag(
                QStringLiteral("<p\\b([^>]*)>(.*?)</p\\s*>"),
                QRegularExpression::DotMatchesEverythingOption);
            static const QRegularExpression spanTag(
                QStringLiteral("<span\\b([^>]*)>(.*?)</span\\s*>"),
                QRegularExpression::DotMatchesEverythingOption);
            static const QRegularExpression brTag(QStringLiteral("<br\\b[^>]*>"));
            static const QRegularExpression beginAttr(
                QStringLiteral("\\bbegin\\s*=\\s*\"([^\"]+)\""));
            static const QRegularExpression endAttr(
                QStringLiteral("\\bend\\s*=\\s*\"([^\"]+)\""));
            auto attrMs = [](const QRegularExpression &re, const QString &attrs) {
                const auto m = re.match(attrs);
                return m.hasMatch() ? ttmlTimeToMs(m.captured(1)) : -1;
            };

            QVector<TtmlLine> timedLines;
            auto pit = pTag.globalMatch(m_fetchedLyrics);
            while (pit.hasNext()) {
                const auto pm = pit.next();
                const QString pAttrs = pm.captured(1);
                TtmlLine line;
                line.startMs = attrMs(beginAttr, pAttrs);
                line.endMs = attrMs(endAttr, pAttrs);
                QString body = pm.captured(2);
                body.replace(brTag, QStringLiteral(" "));

                int cursor = 0;
                int lastEndMs = -1;
                bool endedWithWs = false;
                auto appendRaw = [&](const QString &raw, int beginMs) {
                    appendTimedSegment(line.text, line.words, raw, beginMs, endedWithWs);
                    if (!raw.isEmpty())
                        endedWithWs = raw.at(raw.size() - 1).isSpace();
                };
                auto sit = spanTag.globalMatch(body);
                while (sit.hasNext()) {
                    const auto sm = sit.next();
                    appendRaw(body.mid(cursor, sm.capturedStart() - cursor), -1);
                    const int spanBegin = attrMs(beginAttr, sm.captured(1));
                    const int spanEnd = attrMs(endAttr, sm.captured(1));
                    // The span's own text carries the span's begin time.
                    appendRaw(sm.captured(2), spanBegin);
                    if (spanBegin >= 0 && line.startMs < 0)
                        line.startMs = spanBegin;
                    if (spanEnd >= 0)
                        lastEndMs = spanEnd;
                    cursor = sm.capturedEnd();
                }
                appendRaw(body.mid(cursor), -1);
                if (line.endMs < 0)
                    line.endMs = lastEndMs;
                if (line.text.isEmpty() || line.startMs < 0)
                    continue;
                timedLines.append(line);
            }
            std::stable_sort(timedLines.begin(), timedLines.end(),
                             [](const TtmlLine &a, const TtmlLine &b) {
                                 return a.startMs < b.startMs;
                             });
            for (const auto &entry : timedLines) {
                lines.append(entry.text);
                timestamps.append(entry.startMs);
                allWords.append(entry.words);
                allEnds.append(qMax(0, entry.endMs));
            }
            m_hasTiming = !lines.isEmpty();
            if (lines.isEmpty()) {
                // Unexpected TTML shape: fall back to stripped plain text.
                static const QRegularExpression stripTag(QStringLiteral("<[^>]+>"));
                QString plain = m_fetchedLyrics;
                plain.remove(stripTag);
                plain = decodeLyricEntities(plain);
                for (const QString &rawLine : plain.split(QLatin1Char('\n'))) {
                    const QString text = rawLine.trimmed();
                    if (!text.isEmpty())
                        lines.append(text);
                }
            }
        } else {

            static const QRegularExpression tag(QStringLiteral("<[^>]+>"));
            QString plain = m_fetchedLyrics;
            plain.remove(tag);
            plain.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
            plain.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
            plain.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
            const QStringList rawLines = plain.split(QLatin1Char('\n'));
            for (const QString &raw : rawLines) {
                const QString text = raw.trimmed();
                if (!text.isEmpty())
                    lines.append(text);
            }
        }
    }

    bool centeredPlaceholder = false;
    if (lines.isEmpty()) {
        // ivLyrics centres its unavailable state in the viewport rather
        // than leaving it stranded at the top of the scroll area.
        lines = {m_hasFetched || m_pendingFetches == 0
                     ? QStringLiteral("Lyrics not available for this song.")
                     : QStringLiteral("Loading lyrics…")};
        m_hasTiming = false;
        centeredPlaceholder = true;
    }

    if (timestamps.size() != lines.size()) {
        timestamps.clear();
        const int stepMs = qMax(4000, duration * 1000 / qMax(1, lines.size()));
        for (int i = 0; i < lines.size(); ++i)
            timestamps.append(i * stepMs);
    }

    while (allWords.size() < lines.size())
        allWords.append(QVector<QPair<int, int>>());
    while (allEnds.size() < lines.size())
        allEnds.append(0);
    allWords.resize(lines.size());
    allEnds.resize(lines.size());

    // ivLyrics presentation: centred, bold lines with a breath of space
    // between them (roughly half the font size), tight leading within
    // wrapped lines.
    const int fontSize = lyricFontSize();
    m_appliedFontSize = fontSize;
    m_layout->setSpacing(int(fontSize * 0.5));
    if (centeredPlaceholder)
        m_layout->addStretch(1);
    for (int i = 0; i < lines.size(); ++i) {
        const int timestampMs = timestamps.at(i);
        std::function<void()> onClick;
        if (m_hasTiming) {
            onClick = [timestampMs] {
                PlayerController::instance()->seekTo(timestampMs / 1000);
            };
        }
        auto *line = new LyricLine(lines.at(i), std::move(onClick), this);
        line->setFont(Theme::font(fontSize, QFont::Bold));
        line->setBaseFontSize(fontSize);
        line->setAlignment(Qt::AlignHCenter);
        line->setColor(withAlpha(m_textColor, 150));
        line->setHoverColor(m_textColor);
        line->setEntrance(0.0);
        m_layout->addWidget(line);
        m_lines.append(line);
        m_timestamps.append(timestampMs);
        m_wordTimings.append(allWords.at(i));
        m_lineEnds.append(allEnds.at(i));
    }
    m_layout->addStretch(1);


    auto *entrance = new QVariantAnimation(this);
    entrance->setStartValue(0.0);
    entrance->setEndValue(1.0);
    entrance->setDuration(760);
    entrance->setEasingCurve(Theme::easeOutQuint());
    connect(entrance, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const qreal t = value.toReal();
        for (int i = 0; i < m_lines.size(); ++i) {
            const qreal local = qBound(0.0, t * 1.7 - i * 0.02, 1.0);
            m_lines.at(i)->setEntrance(local);
        }
    });
    connect(entrance, &QVariantAnimation::finished, this, [this, entrance] {
        if (m_entranceAnimation == entrance)
            m_entranceAnimation = nullptr;
        entrance->deleteLater();
    });
    entrance->start();
    m_entranceAnimation = entrance;
    updateWordTimer();
}

void LyricsPage::updateWordTimer()
{
    if (!m_wordTimer)
        return;
    const bool want = m_playing && m_hasTiming && isVisible();
    if (want && !m_wordTimer->isActive())
        m_wordTimer->start();
    else if (!want && m_wordTimer->isActive())
        m_wordTimer->stop();
}

void LyricsPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    updateWordTimer();
    updateBlobTimer();
    pokeChrome();
}

void LyricsPage::hideEvent(QHideEvent *event)
{
    if (m_wordTimer)
        m_wordTimer->stop();
    if (m_blobTimer)
        m_blobTimer->stop();
    if (m_chromeTimer)
        m_chromeTimer->stop();
    QWidget::hideEvent(event);
}

void LyricsPage::mouseMoveEvent(QMouseEvent *event)
{
    pokeChrome();
    QWidget::mouseMoveEvent(event);
}

bool LyricsPage::eventFilter(QObject *watched, QEvent *event)
{
    // Mouse movement over the lyric viewport does not reach this
    // widget's mouseMoveEvent (the scroll area sits in between), so
    // watch the viewport directly to keep the header awake.
    if (watched == m_scroll->viewport() && event->type() == QEvent::MouseMove)
        pokeChrome();
    return QWidget::eventFilter(watched, event);
}

void LyricsPage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int fontSize = lyricFontSize();
    if (fontSize != m_appliedFontSize) {
        m_appliedFontSize = fontSize;
        if (m_layout)
            m_layout->setSpacing(int(fontSize * 0.5));
        for (LyricLine *line : m_lines) {
            line->setFont(Theme::font(fontSize, QFont::Bold));
            line->setBaseFontSize(fontSize);
        }
        // Re-centre on the active line at the new size.
        m_activeLine = -1;
        updateActiveLine(estimatedPositionMs());
    }
    if (!m_embedded && m_bgDebounce)
        m_bgDebounce->start();
}

void LyricsPage::pokeChrome()
{
    if (m_embedded || !isVisible())
        return;
    if (!m_chromeVisible)
        setChromeOpacity(1.0);
    if (m_chromeTimer)
        m_chromeTimer->start();
}

void LyricsPage::setChromeOpacity(qreal opacity)
{
    if (!m_header)
        return;
    m_chromeVisible = opacity > 0.05;
    m_header->setAttribute(Qt::WA_TransparentForMouseEvents, !m_chromeVisible);
    if (m_chromeAnim) {
        m_chromeAnim->stop();
        delete m_chromeAnim;
        m_chromeAnim = nullptr;
    }
    const qreal from = m_headerEffect ? m_headerEffect->opacity() : opacity;
    if (qAbs(from - opacity) < 0.01) {
        if (m_headerEffect)
            m_headerEffect->setOpacity(opacity);
        return;
    }
    auto *anim = new QVariantAnimation(this);
    anim->setStartValue(from);
    anim->setEndValue(opacity);
    anim->setDuration(320);
    anim->setEasingCurve(Theme::easeOutQuint());
    connect(anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        if (m_headerEffect)
            m_headerEffect->setOpacity(value.toReal());
    });
    connect(anim, &QVariantAnimation::finished, this, [this, anim] {
        if (m_chromeAnim == anim)
            m_chromeAnim = nullptr;
        anim->deleteLater();
    });
    m_chromeAnim = anim;
    anim->start();
}

void LyricsPage::updateBlobTimer()
{
    if (!m_blobTimer)
        return;
    const bool want = !m_embedded && isVisible();
    if (want && !m_blobTimer->isActive()) {
        if (!m_blobClock.isValid())
            m_blobClock.start();
        m_blobTimer->start();
    } else if (!want && m_blobTimer->isActive()) {
        m_blobTimer->stop();
    }
}

void LyricsPage::refreshBackground()
{
    if (m_embedded)
        return;
    QSize backdropSize = size();
    if (backdropSize.isEmpty())
        backdropSize = QSize(640, 480);
    if (qMax(backdropSize.width(), backdropSize.height()) > 480)
        backdropSize.scale(480, 480, Qt::KeepAspectRatio);
    const quint64 generation = ++m_bgGeneration;
    const QPixmap art = Theme::coverFor(m_track, 320);

    QThreadPool::globalInstance()->start([art, backdropSize, generation, this] {
        const QImage full = Theme::artworkBackdrop(art, backdropSize);
        const QPixmap pixmap = full.isNull() ? QPixmap() : QPixmap::fromImage(full);
        QMetaObject::invokeMethod(
            this,
            [this, generation, pixmap] {
                if (generation != m_bgGeneration)
                    return;
                if (pixmap.isNull()) {
                    m_bgCurrent = QPixmap();
                    m_bgPrevious = QPixmap();
                    m_bgFade = 1.0;
                } else {
                    m_bgPrevious = m_bgCurrent;
                    m_bgCurrent = pixmap;
                    m_bgFade = m_bgPrevious.isNull() ? 1.0 : 0.0;
                    if (!m_bgPrevious.isNull() && m_bgFadeAnim)
                        m_bgFadeAnim->start();
                }
                update();
            },
            Qt::QueuedConnection);
    });
}

void LyricsPage::paintEvent(QPaintEvent *event)
{
    if (m_embedded) {
        QWidget::paintEvent(event);
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    auto drawBackdrop = [&painter, this](const QPixmap &pixmap, qreal scale, qreal opacity) {
        if (pixmap.isNull() || opacity <= 0.0)
            return;
        const qreal growX = rect().width() * (scale - 1.0) / 2.0;
        const qreal growY = rect().height() * (scale - 1.0) / 2.0;
        const QRectF target = QRectF(rect()).adjusted(-growX, -growY, growX, growY);
        painter.setOpacity(opacity);
        painter.drawPixmap(target, pixmap, QRectF(QPointF(0, 0), pixmap.size()));
        painter.setOpacity(1.0);
    };

    if (!m_bgCurrent.isNull()) {
        if (!m_bgPrevious.isNull() && m_bgFade < 1.0) {
            drawBackdrop(m_bgPrevious, 1.0, 1.0);
            drawBackdrop(m_bgCurrent, 1.06 + 0.04 * m_bgFade, m_bgFade);
        } else {
            drawBackdrop(m_bgCurrent, 1.10, 1.0);
        }
    } else {
        // No artwork yet: deepened palette colour under the same shade,
        // so the page never flashes a light background.
        const QColor base = m_track.color1.isValid() ? m_track.color1.darker(230)
                                                     : QColor("#221E27");
        painter.fillRect(rect(), base);
        QLinearGradient shade(0, 0, 0, height());
        shade.setColorAt(0.0, QColor(0, 0, 0, 105));
        shade.setColorAt(0.55, QColor(0, 0, 0, 80));
        shade.setColorAt(1.0, QColor(0, 0, 0, 165));
        painter.fillRect(rect(), shade);
        QRadialGradient vignette(rect().center(), qMax(width(), height()) * 0.75);
        vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
        vignette.setColorAt(1.0, QColor(0, 0, 0, 140));
        painter.fillRect(rect(), vignette);
    }

    if (!m_blobClock.isValid())
        m_blobClock.start();
    Theme::paintBackdropBlobs(painter, rect(), m_track.color1, m_track.color2,
                              m_blobClock.elapsed() / 1000.0);
}

void LyricsPage::updateActiveLine(int positionMs)
{
    if (m_lines.isEmpty())
        return;



    if (!m_hasTiming) {
        // Untimed lyrics have no real gaps to detect (their
        // timestamps are fabricated evenly) — never show a loader.
        if (m_inInterlude && m_interludeLoader) {
            m_layout->removeWidget(m_interludeLoader);
            m_interludeLoader->hide();
            m_inInterlude = false;
            m_interludeAfter = -1;
        }
        if (m_activeLine != -1) {
            m_activeLine = -1;
            for (LyricLine *line : m_lines) {
                line->setEmphasis(0.0);
                line->setKaraoke(false);
                line->setBlurRadius(0.0);
                line->setColor(withAlpha(m_textColor, 160));
            }
        }
        const int durationMs = qMax(1, m_track.durationSec) * 1000;
        QScrollBar *bar = m_scroll->verticalScrollBar();
        const int target = int(bar->maximum()
                               * qBound(0.0, double(positionMs) / durationMs, 1.0));
        if (qAbs(target - bar->value()) > 24 && m_scrollAnimation->state()
                != QAbstractAnimation::Running) {
            m_scrollAnimation->setStartValue(bar->value());
            m_scrollAnimation->setEndValue(target);
            m_scrollAnimation->start();
        }
        return;
    }

    int active = -1;
    for (int i = 0; i < m_timestamps.size(); ++i) {
        if (m_timestamps.at(i) <= positionMs)
            active = i;
        else
            break;
    }
    // Interludes begin/end *within* a line's reign (when the vocals
    // end, when the next line starts), so evaluate the loader before
    // the unchanged-active-line early return below.
    updateInterlude(positionMs, active);
    if (active == m_activeLine)
        return;
    m_activeLine = active;

    for (int i = 0; i < m_lines.size(); ++i)
        applyLineStyle(i);
    animateLine(active);
    updateWordProgress(positionMs);

    if (active < 0 || active >= m_lines.size())
        return;

    scrollToCenter(m_lines.at(active));
}

void LyricsPage::scrollToCenter(QWidget *widget)
{
    if (!widget || !m_scroll || !m_container)
        return;
    const int y = widget->mapTo(m_container, QPoint(0, 0)).y();
    const int target = y - m_scroll->viewport()->height() / 2 + widget->height() / 2;
    QScrollBar *bar = m_scroll->verticalScrollBar();
    const int clampedTarget = qBound(0, target, bar->maximum());
    // Glide time grows with distance: a normal one-line step settles
    // quickly, a seek across the song still arrives smoothly.
    m_scrollAnimation->setDuration(
        qBound(240, int(qAbs(clampedTarget - bar->value()) * 1.6), 620));
    m_scrollAnimation->stop();
    m_scrollAnimation->setStartValue(bar->value());
    m_scrollAnimation->setEndValue(clampedTarget);
    m_scrollAnimation->start();
}

int LyricsPage::vocalEndEstimate(int lineIndex, int nextStartMs) const
{
    const int startMs = m_timestamps.at(lineIndex);
    if (lineIndex < m_lineEnds.size() && m_lineEnds.at(lineIndex) > startMs)
        return m_lineEnds.at(lineIndex);
    const int totalChars = (lineIndex < m_lines.size())
                               ? m_lines.at(lineIndex)->textSize()
                               : lineIndex < m_wordTimings.size()
                                     ? m_wordTimings.at(lineIndex).size()
                                     : 0;
    // Word-timed lines: the vocals run a little past the last word.
    if (lineIndex < m_wordTimings.size() && !m_wordTimings.at(lineIndex).isEmpty()) {
        const auto &words = m_wordTimings.at(lineIndex);
        const int remainChars = qMax(0, totalChars - words.last().second);
        return qBound(startMs, words.last().first + qMax(300, remainChars * 120),
                      nextStartMs);
    }
    // Line-timed only: same estimate updateWordProgress() fills the
    // karaoke highlight with (never before two thirds of the gap).
    const int gapMs = qMax(0, nextStartMs - startMs);
    return startMs + qMin(gapMs, qMax(gapMs * 2 / 3, 400 + totalChars * 120));
}

bool LyricsPage::interludeAfterAt(int positionMs, int activeLine, int &afterIndex) const
{
    // Only a gap long enough to read as an instrumental break counts;
    // ordinary between-line pauses (a second or two) stay loaderless.
    constexpr int kMinInterludeMs = 3000;
    afterIndex = activeLine;
    if (!m_hasTiming || m_timestamps.isEmpty())
        return false;
    if (activeLine < 0)
        return m_timestamps.first() >= kMinInterludeMs; // intro
    const int nextStartMs = activeLine + 1 < m_timestamps.size()
                                ? m_timestamps.at(activeLine + 1)
                                : (m_track.durationSec > 0 ? m_track.durationSec * 1000 : 0);
    if (nextStartMs <= m_timestamps.at(activeLine))
        return false;
    const int vocalEndMs = vocalEndEstimate(activeLine, nextStartMs);
    return positionMs >= vocalEndMs && nextStartMs - vocalEndMs >= kMinInterludeMs;
}

void LyricsPage::updateInterlude(int positionMs, int activeLine)
{
    int afterIndex = -1;
    const bool want = interludeAfterAt(positionMs, activeLine, afterIndex);
    if (!want) {
        if (m_inInterlude && m_interludeLoader) {
            m_layout->removeWidget(m_interludeLoader);
            m_interludeLoader->hide();
            m_inInterlude = false;
            m_interludeAfter = -1;
            m_layout->activate();
        }
        return;
    }
    if (m_inInterlude && m_interludeAfter == afterIndex)
        return; // already showing in this gap

    if (!m_interludeLoader) {
        m_interludeLoader = new WaveLoaderWidget(m_container);
        // The CSS ink is #FFF; the lyric surfaces (page and embedded
        // fullscreen) are dark artwork backdrops with white text.
        m_interludeLoader->setInkColor(Qt::white);
        m_interludeLoader->hide();
    }
    if (m_inInterlude && m_interludeLoader)
        m_layout->removeWidget(m_interludeLoader);
    // Layout index: timed lyrics have no leading stretch, so gap
    // `afterIndex` sits right after line `afterIndex` (0 = intro).
    m_layout->insertWidget(afterIndex + 1, m_interludeLoader, 0, Qt::AlignHCenter);
    m_interludeLoader->setVisible(true);
    m_inInterlude = true;
    m_interludeAfter = afterIndex;
    m_layout->activate();
    scrollToCenter(m_interludeLoader);
}

void LyricsPage::updateWordProgress(int positionMs)
{
    if (!m_hasTiming || m_activeLine < 0 || m_activeLine >= m_lines.size()
        || m_activeLine >= m_timestamps.size())
        return;

    LyricLine *line = m_lines.at(m_activeLine);
    const int totalChars = line->textSize();
    if (totalChars <= 0)
        return;

    const int startMs = m_timestamps.at(m_activeLine);
    // Vocal end: the source's own line end when known (TTML), else the
    // next line's start.
    int endMs = m_activeLine < m_lineEnds.size() ? m_lineEnds.at(m_activeLine) : 0;
    if (endMs <= startMs)
        endMs = m_activeLine + 1 < m_timestamps.size()
                    ? m_timestamps.at(m_activeLine + 1)
                    : m_track.durationSec * 1000;
    if (endMs <= startMs)
        endMs = startMs + 5000;

    // Word-level timings (TTML / enhanced LRC): interpolate the char
    // position between word boundaries so the fill tracks the vocals
    // instead of the whole inter-line gap.
    const QVector<QPair<int, int>> *words =
        m_activeLine < m_wordTimings.size() ? &m_wordTimings.at(m_activeLine) : nullptr;
    if (words && !words->isEmpty()) {
        const auto &w = *words;
        // Last word boundary at or before the playhead.
        int idx = -1;
        int lo = 0, hi = w.size() - 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            if (w.at(mid).first <= positionMs) {
                idx = mid;
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
        qreal charPos = 0.0;
        if (idx >= 0) {
            const int t0 = w.at(idx).first;
            const int c0 = w.at(idx).second;
            const int t1 = idx + 1 < w.size() ? w.at(idx + 1).first : endMs;
            const int c1 = idx + 1 < w.size() ? w.at(idx + 1).second : totalChars;
            charPos = t1 > t0 ? c0 + (c1 - c0) * qBound(0.0, double(positionMs - t0) / double(t1 - t0), 1.0)
                              : c1;
        }
        line->setWordProgress(qBound(0.0, charPos / double(totalChars), 1.0));
        return;
    }

    // Line-level timing only: filling toward the next line's start
    // makes the highlight lag the vocals whenever they finish early
    // (the common case). Estimate the vocal end from the text length,
    // but never before two thirds of the gap, so slow lines are not
    // rushed. Lines with a known source end keep it.
    const bool hasKnownEnd = m_activeLine < m_lineEnds.size() && m_lineEnds.at(m_activeLine) > startMs;
    if (!hasKnownEnd) {
        const int gapMs = endMs - startMs;
        const int estimatedMs = 400 + totalChars * 120;
        endMs = startMs + qMin(gapMs, qMax(gapMs * 2 / 3, estimatedMs));
    }

    const qreal progress = qBound(0.0, double(positionMs - startMs) / double(endMs - startMs),
                                  1.0);
    line->setWordProgress(progress);
}

void LyricsPage::applyLineStyle(int index)
{
    if (index < 0 || index >= m_lines.size())
        return;




    // ivLyrics depth cue: full strength on the active line, then a
    // gentle alpha falloff with distance (their blur ramp is expressed
    // as alpha here — see LyricLine::setBlurRadius for why real blur
    // effects are off the table).
    int alpha = 150;
    qreal blurRadius = 0.0;
    if (m_activeLine >= 0) {
        const int distance = qAbs(index - m_activeLine);
        alpha = distance == 0 ? 255
                : distance == 1 ? 148
                : distance == 2 ? 112
                : distance == 3 ? 92
                                : 78;
        // (Blur removed — see LyricLine::setBlurRadius; alpha dimming
        // above carries the distance cue.)
        blurRadius = distance == 1 ? 1.4 : distance == 2 ? 2.6 : 0.0;
    }
    m_lines.at(index)->setKaraoke(index == m_activeLine && m_hasTiming);
    m_lines.at(index)->setBlurRadius(blurRadius);
    m_lines.at(index)->setColor(withAlpha(m_textColor, alpha));
}

void LyricsPage::animateLine(int index)
{
    if (index < 0 || index >= m_lines.size())
        return;



    const int previous = m_animatedLine;
    m_animatedLine = index;

    if (m_lineAnimation) {
        m_lineAnimation->stop();
        m_lineAnimation->deleteLater();
        m_lineAnimation = nullptr;
    }
    auto *animation = new QVariantAnimation(this);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    animation->setDuration(400);
    animation->setEasingCurve(Theme::easeOutQuint());
    connect(animation, &QVariantAnimation::valueChanged, this,
            [this, index, previous](const QVariant &value) {
                const qreal t = value.toReal();
                if (index < m_lines.size()) {
                    m_lines.at(index)->setEmphasis(t);
                    m_lines.at(index)->setColor(withAlpha(m_textColor, int(148 + 107 * t)));
                }
                if (previous >= 0 && previous < m_lines.size() && previous != index)
                    m_lines.at(previous)->setEmphasis(1.0 - t);
            });
    connect(animation, &QVariantAnimation::finished, this, [this, animation] {
        if (m_lineAnimation == animation)
            m_lineAnimation = nullptr;
        animation->deleteLater();
    });
    animation->start();
    m_lineAnimation = animation;
}
