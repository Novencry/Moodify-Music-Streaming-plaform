#include "LyricsPage.h"
#include "LyricsPage_p.h"

#include "Theme.h"
#include "WaveLoader.h"

#include <QFont>
#include <QPropertyAnimation>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>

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
