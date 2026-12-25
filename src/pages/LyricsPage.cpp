#include "LyricsPage.h"
#include "AppContext.h"
#include "LyricsPage_p.h"

#include "ArtworkCache.h"
#include "Backend.h"
#include "NowPlayingSource.h"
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

LyricsPage::LyricsPage(moodify::AppContext &context, QWidget *parent, bool embedded)
    : QWidget(parent)
    , m_context(context)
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
    m_coverThumb = new CoverWidget(m_context, m_header);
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
    // Settings → Developer → Lyrics. Refetches Lyrica only; the
    // fallback providers' result stays as the safety net.
    m_translateButton = new QToolButton(m_header);
    m_translateButton->setText(tr("Translate"));
    m_translateButton->setCheckable(true);
    m_translateButton->setCursor(Qt::PointingHandCursor);
    m_translateButton->setFixedHeight(36);
    m_translateButton->setToolTip(QStringLiteral(
        "Translate lyrics with your Lyrica server (set up in Settings, Developer mode)"));
    {
        LyricaClient *lyrica = m_context.backend.lyrica();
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
                LyricaClient *lyrica = m_context.backend.lyrica();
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
    closeButton->setToolTip(tr("Close lyrics"));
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
    connect(m_blobTimer, &QTimer::timeout, this, [this] {
        m_blobSeconds += m_blobTimer->interval() / 1000.0;
        update();
    });
    m_bgDebounce = new QTimer(this);
    m_bgDebounce->setSingleShot(true);
    m_bgDebounce->setInterval(120);
    connect(m_bgDebounce, &QTimer::timeout, this, [this] { refreshBackground(); });
    m_bgFadeAnim = new QVariantAnimation(this);
    m_bgFadeAnim->setStartValue(0.0);
    m_bgFadeAnim->setEndValue(1.0);
    // Android's lyrics screen crossfades its artwork backdrop over 700 ms.
    m_bgFadeAnim->setDuration(700);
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

    PlayerController *player = &m_context.playerController;
    // Follows the Discord bot during a Discord play, the local player otherwise.
    followNowPlaying(
        m_context, this,
        {[this](const Track &track) { setTrack(track); },
         [this](bool playing) {
             if (!playing && m_playing)
                 m_basePositionMs = estimatedPositionMs();
             m_playing = playing;
             if (playing)
                 m_positionClock.restart();
             updateWordTimer();
             updateBlobTimer();
         },
         [this](int positionMs, int) {
             m_basePositionMs = positionMs;
             m_positionClock.restart();
             if (!isVisible())
                 return; // line styles refresh on the next tick after show
             updateActiveLine(positionMs);
             updateWordProgress(positionMs);
         }});

    LyricsClient *lyrics = m_context.backend.lyrics();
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
        updateActiveLine(m_context.playerController.positionMilliseconds());
    };
    connect(lyrics, &LyricsClient::lyricsFailed, this, onFetchFailed);
    connect(m_context.backend.lyrica(), &LyricaClient::lyricsFailed, this, onFetchFailed);

    connect(m_context.backend.lyrica(), &LyricaClient::lyricsReady, this,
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




    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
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
    m_basePositionMs = m_context.playerController.positionMilliseconds();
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
    m_basePositionMs = m_context.playerController.positionMilliseconds();
    m_positionClock.restart();
    updateActiveLine(m_basePositionMs);
    updateWordProgress(m_basePositionMs);



    m_queryArtist = cleanedArtist(track.artist);
    m_queryTitle = cleanedTitle(track.title);
    m_context.backend.lyrics()->fetch(m_queryArtist, m_queryTitle, track.album,
                                         track.durationSec, track.id);

    if (lyricaEnabled) {
        m_context.backend.lyrica()->fetch(m_queryArtist, m_queryTitle, track.album,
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
// creep linearly toward the next line's start; visibly behind the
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
            onClick = [this, timestampMs] {
                m_context.playerController.seekTo(timestampMs / 1000);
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
        // Every line must be fully in when t reaches 1, however many there are.
        constexpr qreal kMaxDelay = 0.7;
        for (int i = 0; i < m_lines.size(); ++i) {
            const qreal delay = qMin(i * 0.02, kMaxDelay);
            const qreal local = qBound(0.0, t * (1.0 + kMaxDelay) - delay, 1.0);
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

