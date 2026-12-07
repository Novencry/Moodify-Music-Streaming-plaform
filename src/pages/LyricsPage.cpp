#include "LyricsPage.h"

#include "Backend.h"
#include "LyricsClient.h"
#include "LyricaClient.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "Theme.h"

#include <QEnterEvent>
#include <QGraphicsBlurEffect>
#include <QKeyEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPropertyAnimation>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QScrollBar>
#include <QShowEvent>
#include <QHideEvent>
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
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setColor(QColor(0, 0, 0, 150));

        // Blur effect object exists but is installed lazily (see
        // setBlurRadius): a permanently installed QGraphicsBlurEffect
        // forces an offscreen render of every line on every repaint,
        // even at radius 0.
        m_blurEffect = new QGraphicsBlurEffect(this);
        m_blurEffect->setBlurRadius(0.0);
        m_blurEffect->setEnabled(false);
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
    void setWordProgress(qreal progress)
    {
        const qreal bounded = qBound(0.0, progress, 1.0);
        // Skip repaint when the change is sub-character (the word timer
        // fires at 60 Hz; most ticks don't move the karaoke fill).
        if (qAbs(bounded - m_wordProgress) * qMax(1, m_text.size()) < 0.5)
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
    void setBlurRadius(qreal radius)
    {
        if (!m_blurEffect)
            return;
        if (qAbs(radius - m_blurRadius) < 0.01
            && (!m_blurAnimation || m_blurAnimation->state() != QAbstractAnimation::Running))
            return; // unchanged target: don't restart an animation per line
        if (!m_blurAnimation) {
            m_blurAnimation = new QVariantAnimation(this);
            m_blurAnimation->setDuration(240);
            m_blurAnimation->setEasingCurve(Theme::easeOutQuint());
            connect(m_blurAnimation, &QVariantAnimation::valueChanged, this,
                    [this](const QVariant &value) {
                        m_blurRadius = value.toReal();
                        if (m_blurRadius > 0.01) {
                            if (graphicsEffect() != m_blurEffect) {
                                m_blurEffect->setEnabled(true);
                                setGraphicsEffect(m_blurEffect);
                            }
                            m_blurEffect->setBlurRadius(m_blurRadius);
                        } else if (graphicsEffect() == m_blurEffect) {
                            setGraphicsEffect(nullptr);
                        }
                    });
        }
        m_blurAnimation->stop();
        m_blurAnimation->setDuration(
            Theme::scaledDuration(240, m_blurRadius / 4.0, radius / 4.0));
        m_blurAnimation->setStartValue(m_blurRadius);
        m_blurAnimation->setEndValue(radius);
        m_blurAnimation->start();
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
        m_hfwResult = textHeight + 16;
        return m_hfwResult;
    }
    QSize sizeHint() const override { return QSize(820, heightForWidth(820)); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QFont lineFont = font();
        lineFont.setPixelSize(qMax(8, int(m_pixelSize * (1.0 + 0.06 * m_emphasis))));
        painter.setFont(lineFont);
        painter.setOpacity(0.10 + 0.90 * m_entrance);
        painter.translate(0, (1.0 - m_entrance) * 14.0);
        const QRect textRect = rect().adjusted(2 + m_xOffset, 6, -2 + m_xOffset, -6);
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
        const int unlitAlpha = int(litColor.alpha() * 0.42);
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
    QGraphicsBlurEffect *m_blurEffect = nullptr;
    QVariantAnimation *m_blurAnimation = nullptr;
    qreal m_blurRadius = 0.0;
    bool m_hover = false;
    Qt::Alignment m_alignment = Qt::AlignLeft;
};

LyricsPage::LyricsPage(QWidget *parent, bool embedded)
    : QWidget(parent)
    , m_embedded(embedded)
{
    if (!m_embedded)
        setAutoFillBackground(true);
    else
        m_textColor = QColor(255, 255, 255);
    setFocusPolicy(Qt::StrongFocus);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *header = new QWidget(this);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(32, 18, 32, 10);
    auto *textColumn = new QVBoxLayout;
    textColumn->setSpacing(2);
    m_title = new QLabel(QStringLiteral("Lyrics"), header);
    m_title->setFont(Theme::font(24, QFont::Black));
    m_artist = new QLabel(QStringLiteral("Play a song to see lyrics"), header);
    m_artist->setObjectName(QStringLiteral("MutedLabel"));
    textColumn->addWidget(m_title);
    textColumn->addWidget(m_artist);
    headerLayout->addLayout(textColumn);
    headerLayout->addStretch(1);
    auto *mic = new QLabel(header);
    mic->setPixmap(Theme::iconPixmap(QStringLiteral("mic"), Theme::text(), 22));
    headerLayout->addWidget(mic);
    headerLayout->addSpacing(6);

    auto *closeButton = new QToolButton(header);
    closeButton->setObjectName(QStringLiteral("IconButton"));
    closeButton->setIcon(Theme::icon(QStringLiteral("close"), Theme::text(), 18));
    closeButton->setIconSize(QSize(18, 18));
    closeButton->setToolTip(QStringLiteral("Close lyrics"));
    closeButton->setCursor(Qt::PointingHandCursor);
    closeButton->setFixedSize(36, 36);
    closeButton->setAutoRaise(true);
    headerLayout->addWidget(closeButton);
    connect(closeButton, &QToolButton::clicked, this, [this] { emit closeRequested(); });

    header->setVisible(!m_embedded);
    root->addWidget(header);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);

    m_container = new QWidget(m_scroll);
    m_container->setAutoFillBackground(false);
    auto *outer = new QHBoxLayout(m_container);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto *inner = new QWidget(m_container);



    inner->setMaximumWidth(m_embedded ? 720 : 820);



    inner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_layout = new QVBoxLayout(inner);
    m_layout->setContentsMargins(m_embedded ? 0 : 12, 40, 0, m_embedded ? 120 : 180);
    m_layout->setSpacing(4);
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

    if (!m_embedded) {
        const QColor base = track.color1.isValid() ? track.color1 : QColor("#1E3A8A");
        const QColor background(
            qMin(255, int(255 - (255 - base.red()) * 0.35)), qMin(255, int(255 - (255 - base.green()) * 0.35)),
        qMin(255, int(255 - (255 - base.blue()) * 0.35)));
        QPalette palette = this->palette();
        palette.setColor(QPalette::Window, background);
        setPalette(palette);
        update();
    }

    m_scroll->verticalScrollBar()->setValue(0);
    m_hasFetched = false;
    m_lyricaResolved = false;
    m_fetchedLyrics.clear();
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

    if (QSettings().value(QStringLiteral("moodify/lyrica/enabled"), true).toBool()) {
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
    return m_embedded ? 52 : 44;
}

int LyricsPage::estimatedPositionMs() const
{
    if (!m_playing || !m_positionClock.isValid())
        return m_basePositionMs;
    return m_basePositionMs + int(m_positionClock.elapsed());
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
    while (QLayoutItem *item = m_layout->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
        delete item;
    }
    m_lines.clear();
    m_timestamps.clear();
    m_hasTiming = false;

    const int duration = qMax(60, m_track.durationSec);
    QStringList lines;
    QVector<int> timestamps;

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


            QVector<QPair<int, QString>> timed;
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

                for (int stamp : stamps)
                    timed.append({qMax(0, stamp + offsetMs), text});
            }
            std::stable_sort(timed.begin(), timed.end(),
                             [](const auto &a, const auto &b) { return a.first < b.first; });
            for (const auto &entry : timed) {
                lines.append(entry.second);
                timestamps.append(entry.first);
            }
            m_hasTiming = !timed.isEmpty();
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

    if (lines.isEmpty()) {


        lines = {QStringLiteral("Lyrics not available for this song.")};
        m_hasTiming = false;
    }

    if (timestamps.size() != lines.size()) {
        timestamps.clear();
        const int stepMs = qMax(4000, duration * 1000 / qMax(1, lines.size()));
        for (int i = 0; i < lines.size(); ++i)
            timestamps.append(i * stepMs);
    }

    for (int i = 0; i < lines.size(); ++i) {
        const int timestampMs = timestamps.at(i);
        auto *line = new LyricLine(lines.at(i), [timestampMs] {
            PlayerController::instance()->seekTo(timestampMs / 1000);
        }, this);
        line->setFont(Theme::font(lyricFontSize(), QFont::Bold));
        line->setBaseFontSize(lyricFontSize());
        line->setAlignment(m_embedded ? Qt::AlignHCenter : Qt::AlignLeft);
        line->setColor(withAlpha(m_textColor, 150));
        line->setHoverColor(m_textColor);
        line->setEntrance(0.0);
        m_layout->addWidget(line);
        m_lines.append(line);
        m_timestamps.append(timestampMs);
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
}

void LyricsPage::hideEvent(QHideEvent *event)
{
    if (m_wordTimer)
        m_wordTimer->stop();
    QWidget::hideEvent(event);
}

void LyricsPage::updateActiveLine(int positionMs)
{
    if (m_lines.isEmpty())
        return;



    if (!m_hasTiming) {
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
    if (active == m_activeLine)
        return;
    m_activeLine = active;

    for (int i = 0; i < m_lines.size(); ++i)
        applyLineStyle(i);
    animateLine(active);
    updateWordProgress(positionMs);

    if (active < 0 || active >= m_lines.size())
        return;

    LyricLine *line = m_lines.at(active);
    const int y = line->mapTo(m_container, QPoint(0, 0)).y();
    const int target = y - m_scroll->viewport()->height() / 2 + line->height() / 2;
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

void LyricsPage::updateWordProgress(int positionMs)
{
    if (!m_hasTiming || m_activeLine < 0 || m_activeLine >= m_lines.size()
        || m_activeLine >= m_timestamps.size())
        return;

    const int startMs = m_timestamps.at(m_activeLine);
    int endMs = m_activeLine + 1 < m_timestamps.size()
                    ? m_timestamps.at(m_activeLine + 1)
                    : m_track.durationSec * 1000;
    if (endMs <= startMs)
        endMs = startMs + 5000;

    const qreal progress = qBound(0.0, double(positionMs - startMs) / double(endMs - startMs),
                                  1.0);
    m_lines.at(m_activeLine)->setWordProgress(progress);
}

void LyricsPage::applyLineStyle(int index)
{
    if (index < 0 || index >= m_lines.size())
        return;




    int alpha = 150;
    qreal blurRadius = 0.0;
    if (m_activeLine >= 0) {
        const int distance = qAbs(index - m_activeLine);
        alpha = distance == 0 ? 255 : qMax(46, 160 - distance * 34);
        // Blur only the two neighboring lines; farther lines rely on
        // alpha dimming (a blur effect per line forces offscreen
        // rendering of every line widget on every repaint).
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
                    m_lines.at(index)->setColor(withAlpha(m_textColor, int(160 + 95 * t)));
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
