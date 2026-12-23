#include "ArtistAboutCard.h"

#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "CardKeyboard.h"
#include "DeezerArtistClient.h"
#include "ElideLabel.h"
#include "Navigation.h"
#include "SavedLibrary.h"
#include "Theme.h"
#include "TwoLineText.h"

#include <QHBoxLayout>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStandardPaths>
#include <QVBoxLayout>

using namespace moodify;

FollowButton::FollowButton(AppContext &context, QWidget *parent)
    : QPushButton(parent)
    , m_context(context)
{
    setObjectName(QStringLiteral("FollowPill"));
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(28);
    connect(this, &QPushButton::clicked, this, [this] {
        SavedLibrary &library = m_context.savedLibrary;
        library.setArtistSaved(m_artist, !library.isArtistSaved(m_artist));
    });
    connect(&m_context.savedLibrary, &SavedLibrary::libraryChanged, this, &FollowButton::refresh);
}

void FollowButton::setArtist(const QString &name)
{
    m_artist = name;
    refresh();
}

void FollowButton::refresh()
{
    const bool following = m_context.savedLibrary.isArtistSaved(m_artist);
    setText(following ? tr("Following") : tr("Follow"));
    setAccessibleName(following ? tr("Unfollow %1").arg(m_artist) : tr("Follow %1").arg(m_artist));
}

// The artist's photo under the card's title; only the title without one.
class ArtistAboutCard::Photo final : public QWidget
{
public:
    Photo(AppContext &context, QWidget *parent)
        : QWidget(parent)
        , m_context(context)
    {
        connect(&context.artworkCache, &ArtworkCache::artworkReady, this, [this](const QString &key) {
            if (key == m_key)
                refresh();
        });
        refresh();
    }

    void setPicture(const QString &artist, const QString &url)
    {
        m_key = url.isEmpty() ? QString() : QStringLiteral("artist-photo:") + artist.toLower();
        if (!url.isEmpty())
            m_context.artworkCache.requestArtwork(m_key, url);
        refresh();
    }

protected:
    void resizeEvent(QResizeEvent *) override { refresh(); }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!m_photo.isNull()) {
            const qreal radius = Theme::corner(Theme::kMediaRadius);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(rect()).adjusted(0, 0, 0, radius), radius, radius);
            painter.setClipPath(clip);
            // Fill the width from the top; the crop falls below the face.
            const QSizeF source(m_photo.width(), qreal(m_photo.width()) * height() / width());
            painter.drawPixmap(QRectF(rect()), m_photo, QRectF(QPointF(0, 0), source));
            QLinearGradient shade(0, 0, 0, 80);
            shade.setColorAt(0.0, QColor(0, 0, 0, 150));
            shade.setColorAt(1.0, QColor(0, 0, 0, 0));
            painter.fillRect(rect(), shade);
        }
        painter.setFont(Theme::font(14, QFont::Bold));
        painter.setPen(m_photo.isNull() ? Theme::panelText(this) : QColor(Qt::white));
        painter.drawText(QRect(14, 12, width() - 28, 22), Qt::AlignLeft | Qt::AlignVCenter,
                         ArtistAboutCard::tr("About the artist"));
    }

private:
    void refresh()
    {
        m_photo = m_key.isEmpty() ? QPixmap() : m_context.artworkCache.artworkFor(m_key, 512);
        setFixedHeight(m_photo.isNull() ? 38 : width() * 2 / 3);
        update();
    }

    AppContext &m_context;
    QString m_key;
    QPixmap m_photo;
};

// Muted text on at most three lines.
class ArtistAboutCard::Clamp final : public QWidget
{
public:
    using QWidget::QWidget;

    void setText(const QString &text)
    {
        m_text = text.simplified();
        setVisible(!m_text.isEmpty());
        layOut();
    }

protected:
    void resizeEvent(QResizeEvent *) override { layOut(); }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setFont(Theme::font(12));
        painter.setPen(Theme::panelMuted(this));
        painter.drawText(rect(), Qt::AlignLeft | Qt::AlignTop, m_lines.join(QLatin1Char('\n')));
    }

private:
    void layOut()
    {
        const QFont font = Theme::font(12);
        m_lines = clampedLines(m_text, font, width(), 3);
        setFixedHeight(qMax(1, int(m_lines.size())) * QFontMetrics(font).lineSpacing() + 2);
        update();
    }

    QString m_text;
    QStringList m_lines;
};

ArtistAboutCard::ArtistAboutCard(AppContext &context, QWidget *parent)
    : QFrame(parent)
    , m_context(context)
{
    setObjectName(QStringLiteral("Card"));
    setCursor(Qt::PointingHandCursor);
    CardKeyboard::enable(this);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 14);
    layout->setSpacing(10);
    m_photo = new Photo(context, this);
    layout->addWidget(m_photo);

    auto *body = new QVBoxLayout;
    body->setContentsMargins(14, 0, 14, 0);
    body->setSpacing(6);
    m_name = new ElideLabel(this);
    m_name->setObjectName(QStringLiteral("CardTitle"));
    body->addWidget(m_name);
    auto *row = new QHBoxLayout;
    m_fans = new QLabel(this);
    m_fans->setObjectName(QStringLiteral("MutedLabel"));
    m_follow = new FollowButton(context, this);
    row->addWidget(m_fans, 1);
    row->addWidget(m_follow);
    body->addLayout(row);
    m_bio = new Clamp(this);
    body->addWidget(m_bio);
    layout->addLayout(body);
}

void ArtistAboutCard::setArtist(const QString &name, const QString &knownBio)
{
    if (name == m_artist)
        return;
    delete m_client; // drops replies about the previous artist
    m_client = nullptr;
    m_artist = name;
    static_cast<ElideLabel *>(m_name)->setText(name);
    setAccessibleName(tr("About %1").arg(name));
    m_follow->setArtist(name);
    ArtistAbout &about = m_known[name];
    if (about.bio.isEmpty())
        about.bio = knownBio;
    showAbout(about);
    if (isVisible())
        lookUp();
}

void ArtistAboutCard::showAbout(const ArtistAbout &about)
{
    m_photo->setPicture(m_artist, about.pictureUrl);
    m_fans->setText(about.fans > 0
                        ? tr("%1 fans").arg(QLocale(QLocale::English).toString(about.fans))
                        : QString());
    m_bio->setText(about.bio);
}

void ArtistAboutCard::lookUp()
{
    // Tests stay off the network.
    if (m_client || m_artist.isEmpty() || !m_known.value(m_artist).pictureUrl.isEmpty() || QStandardPaths::isTestModeEnabled())
        return;
    m_client = new DeezerArtistClient(m_context.backend.network(), this);
    connect(m_client, &DeezerArtistClient::artistFound, this, [this](qint64 fans, const QString &pictureUrl) {
        ArtistAbout &about = m_known[m_artist];
        about.fans = fans;
        about.pictureUrl = pictureUrl;
        showAbout(about);
    });
    connect(m_client, &DeezerArtistClient::bioLoaded, this, [this](const QString &bio) {
        ArtistAbout &about = m_known[m_artist];
        about.bio = bio;
        showAbout(about);
    });
    m_client->fetchAbout(m_artist);
}

void ArtistAboutCard::showEvent(QShowEvent *event)
{
    QFrame::showEvent(event);
    lookUp();
}

void ArtistAboutCard::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        emit m_context.navigation.openArtistRequested(m_artist);
    event->accept();
}

void ArtistAboutCard::keyPressEvent(QKeyEvent *event)
{
    if (CardKeyboard::isActivationKey(event))
        emit m_context.navigation.openArtistRequested(m_artist);
    else
        QFrame::keyPressEvent(event);
}

void ArtistAboutCard::paintEvent(QPaintEvent *event)
{
    QFrame::paintEvent(event);
    QPainter painter(this);
    CardKeyboard::paintFocusRing(this, painter, Theme::corner(Theme::kMediaRadius));
}

CreditsCard::CreditsCard(AppContext &context, QWidget *parent)
    : QFrame(parent)
    , m_context(context)
{
    setObjectName(QStringLiteral("Card"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 14);
    layout->setSpacing(12);
    auto *title = new QLabel(tr("Credits"), this);
    title->setObjectName(QStringLiteral("CardTitle"));
    layout->addWidget(title);
    m_rows = new QVBoxLayout;
    m_rows->setSpacing(12);
    layout->addLayout(m_rows);
}

void CreditsCard::setTrack(const Track &track)
{
    while (QLayoutItem *item = m_rows->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    // Only artists the song names: writers and producers are not known.
    const QVector<ArtistCredit> credits = creditedArtists(track);
    for (const ArtistCredit &credit : credits) {
        auto *row = new QWidget(this);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(8);
        auto *text = new QVBoxLayout;
        text->setSpacing(2);
        auto *name = new ElideLabel(row);
        name->setText(credit.name);
        auto *role = new QLabel(credit.featured ? tr("Featured artist") : tr("Main artist"), row);
        role->setObjectName(QStringLiteral("SmallMuted"));
        text->addWidget(name);
        text->addWidget(role);
        auto *follow = new FollowButton(m_context, row);
        follow->setArtist(credit.name);
        layout->addLayout(text, 1);
        layout->addWidget(follow);
        m_rows->addWidget(row);
    }
    setVisible(!credits.isEmpty());
}
