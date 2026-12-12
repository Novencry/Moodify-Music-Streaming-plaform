#include "WrappedPage.h"

#include "AppContext.h"
#include "ListeningStats.h"
#include "ModalDialog.h"
#include "PlayerController.h"
#include "Theme.h"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QVBoxLayout>

using namespace moodify;

namespace {

void clearLayout(QLayout *layout)
{
    if (!layout)
        return;
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget())
            widget->deleteLater();
        delete item;
    }
}

QLabel *sectionLabel(QWidget *parent, const QString &text)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("SectionTitle"));
    return label;
}

QLabel *rowLabel(QWidget *parent, const QString &text)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    return label;
}

} // namespace

WrappedPage::WrappedPage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 16, 24, 16);
    root->setSpacing(12);

    auto *headerRow = new QHBoxLayout;
    auto *title = new QLabel(tr("Your Year in Music"), this);
    title->setObjectName(QStringLiteral("SectionTitle"));
    headerRow->addWidget(title);
    headerRow->addStretch(1);
    auto *exportButton = new QPushButton(tr("Export summary card"), this);
    exportButton->setObjectName(QStringLiteral("OutlinePill"));
    exportButton->setCursor(Qt::PointingHandCursor);
    headerRow->addWidget(exportButton);
    root->addLayout(headerRow);

    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget(scroll);
    m_layout = new QVBoxLayout(content);
    m_layout->setContentsMargins(0, 8, 0, 24);
    m_layout->setSpacing(18);
    scroll->setWidget(content);
    root->addWidget(scroll, 1);

    connect(exportButton, &QPushButton::clicked, this, [this] { exportSummaryCard(); });
}

void WrappedPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    rebuild();
}

void WrappedPage::rebuild()
{
    clearLayout(m_layout);

    const int year = QDate::currentDate().year();
    const qint64 since = QDate(year, 1, 1).startOfDay().toSecsSinceEpoch();
    moodify::ListeningStats *stats = m_context.playerController.listeningStats();

    m_hasData = stats != nullptr;
    if (!m_hasData) {
        m_layout->addWidget(rowLabel(this, tr("No listening data yet — play some songs first.")));
        m_layout->addStretch(1);
        return;
    }

    m_data = moodify::buildWrapped(year, stats->topTracks(50, since), stats->topArtists(10, since),
                                   stats->totalPlays(since), stats->totalListenedSec(since));

    const qint64 minutes = m_data.totalListenedSec / 60;
    auto *minutesLabel = new QLabel(
        tr("%1 minutes listened in %2").arg(QLocale::system().toString(minutes)).arg(year), this);
    minutesLabel->setObjectName(QStringLiteral("SectionTitle"));
    m_layout->addWidget(minutesLabel);
    m_layout->addWidget(rowLabel(
        this, tr("%n qualified play(s)", nullptr, m_data.totalPlays)));

    if (!m_data.topArtists.isEmpty()) {
        m_layout->addWidget(sectionLabel(this, tr("Top artists")));
        for (int i = 0; i < m_data.topArtists.size() && i < 5; ++i) {
            const moodify::TopArtist &artist = m_data.topArtists.at(i);
            m_layout->addWidget(rowLabel(
                this, tr("%1. %2 — %3 plays").arg(i + 1).arg(artist.name).arg(artist.plays)));
        }
    }

    if (!m_data.topTracks.isEmpty()) {
        m_layout->addWidget(sectionLabel(this, tr("Top tracks")));
        for (int i = 0; i < m_data.topTracks.size() && i < 10; ++i) {
            const moodify::TopTrack &entry = m_data.topTracks.at(i);
            m_layout->addWidget(rowLabel(
                this, tr("%1. %2 — %3 (%4 plays)")
                          .arg(i + 1)
                          .arg(entry.track.title, entry.track.artist)
                          .arg(entry.plays)));
        }
    }

    if (!m_data.topGenres.isEmpty()) {
        m_layout->addWidget(sectionLabel(this, tr("Top genres")));
        QStringList genres;
        for (const auto &genre : m_data.topGenres)
            genres.append(QStringLiteral("%1 (%2)").arg(genre.first).arg(genre.second));
        m_layout->addWidget(rowLabel(this, genres.join(QStringLiteral(" • "))));
    }

    if (m_data.topTracks.isEmpty() && m_data.topArtists.isEmpty())
        m_layout->addWidget(rowLabel(this, tr("Nothing qualified yet this year — plays of 30 seconds or more count here.")));

    m_layout->addStretch(1);
}

void WrappedPage::exportSummaryCard()
{
    if (!m_hasData)
        return;
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save summary card"),
        QStringLiteral("moodify-wrapped-%1.png").arg(m_data.year),
        tr("PNG images (*.png)"));
    if (path.isEmpty())
        return;

    QPixmap card(1080, 1080);
    card.fill(QColor(0x12, 0x12, 0x1A));
    QPainter painter(&card);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(QRectF(0, 0, 1080, 18), Theme::accent());

    const QRectF margin(72, 64, 936, 952);
    painter.setPen(Qt::white);
    QFont titleFont(QStringLiteral("Poppins"));
    titleFont.setPixelSize(44);
    titleFont.setWeight(QFont::Bold);
    painter.setFont(titleFont);
    painter.drawText(margin.topLeft(), QStringLiteral("MOODIFY WRAPPED %1").arg(m_data.year));

    const qint64 minutes = m_data.totalListenedSec / 60;
    QFont bigFont(QStringLiteral("Poppins"));
    bigFont.setPixelSize(120);
    bigFont.setWeight(QFont::Black);
    painter.setFont(bigFont);
    painter.drawText(QRectF(margin.left(), 220, margin.width(), 160),
                     QStringLiteral("%1").arg(QLocale::system().toString(minutes)));
    QFont subFont(QStringLiteral("Poppins"));
    subFont.setPixelSize(40);
    painter.setFont(subFont);
    painter.setPen(QColor(0xC6, 0xC6, 0xD2));
    painter.drawText(QRectF(margin.left(), 390, margin.width(), 56),
                     QStringLiteral("minutes listened  •  %1 plays").arg(m_data.totalPlays));

    qreal y = 540;
    const auto drawLine = [&painter, margin, &y](const QString &text) {
        painter.setPen(Qt::white);
        QFont font(QStringLiteral("Poppins"));
        font.setPixelSize(42);
        painter.setFont(font);
        const QRectF rect(margin.left(), y, margin.width(), 60);
        painter.drawText(rect, text.left(48));
        y += 72;
    };
    if (!m_data.topArtists.isEmpty())
        drawLine(QStringLiteral("Top artist: %1").arg(m_data.topArtists.first().name));
    if (!m_data.topTracks.isEmpty()) {
        const moodify::TopTrack &top = m_data.topTracks.first();
        drawLine(QStringLiteral("Top track: %1").arg(top.track.title));
        drawLine(QStringLiteral("%1").arg(top.track.artist));
    }
    if (!m_data.topGenres.isEmpty()) {
        QStringList genres;
        for (const auto &genre : m_data.topGenres)
            genres.append(genre.first);
        drawLine(QStringLiteral("Genres: %1").arg(genres.join(QStringLiteral(", "))));
    }
    painter.end();

    if (card.save(path))
        emit PlayerController::instance()->noticeShown(
            tr("Summary card saved to %1").arg(QDir::toNativeSeparators(path)));
    else
        ModalDialog::inform(this, tr("Could not save"), tr("Writing %1 failed.").arg(path));
}
