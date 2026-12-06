#pragma once

#include <QLabel>
#include <QResizeEvent>




class WrapLabel : public QLabel
{
public:
    using QLabel::QLabel;

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        if (!wordWrap() || width() <= 0)
            return;
        const int wrapped = heightForWidth(width());
        if (wrapped > 0 && minimumHeight() != wrapped)
            setMinimumHeight(wrapped);
    }
};
