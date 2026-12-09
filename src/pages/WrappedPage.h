#pragma once

#include "WrappedStats.h"

#include <QWidget>

class QVBoxLayout;

namespace moodify {
struct AppContext;
}

// Year-in-music recap: total listening time, top artists/tracks/genres
// from ListeningStats for the current calendar year, plus an exportable
// summary card (PNG) for sharing.
class WrappedPage : public QWidget
{
    Q_OBJECT
public:
    explicit WrappedPage(moodify::AppContext &context, QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void rebuild();
    void exportSummaryCard();

    moodify::AppContext &m_context;
    QVBoxLayout *m_layout = nullptr;
    moodify::WrappedData m_data;
    bool m_hasData = false;
};
