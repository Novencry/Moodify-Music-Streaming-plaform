#pragma once

#include <QLabel>
#include <QResizeEvent>

// A one-line label that shortens its text with "..." to fit, so a long
// title never sets the minimum width of the layout it sits in.
class ElideLabel : public QLabel
{
public:
    using QLabel::QLabel;

    void setText(const QString &text)
    {
        m_fullText = text;
        refresh();
        updateGeometry(); // the shortened text may be unchanged
    }
    QString fullText() const { return m_fullText; }

    QSize minimumSizeHint() const override
    {
        return QSize(0, QLabel::minimumSizeHint().height());
    }
    QSize sizeHint() const override
    {
        const QSize hint = QLabel::sizeHint();
        return QSize(fontMetrics().horizontalAdvance(m_fullText) + contentsMargins().left()
                         + contentsMargins().right(),
                     hint.height());
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        refresh();
    }

private:
    void refresh()
    {
        const int room = contentsRect().width();
        const QString shown = fontMetrics().elidedText(m_fullText, Qt::ElideRight, qMax(0, room));
        QLabel::setText(shown);
        setToolTip(shown == m_fullText ? QString() : m_fullText);
    }

    QString m_fullText;
};
