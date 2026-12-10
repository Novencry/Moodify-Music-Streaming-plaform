#include "LocalTagDialog.h"

#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

LocalTagDialog::LocalTagDialog(const QString &path, QWidget *parent)
    : QDialog(parent)
    , m_path(path)
{
    setWindowTitle(tr("Edit tags"));
    setModal(true);

    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    m_titleEdit = new QLineEdit(this);
    m_artistEdit = new QLineEdit(this);
    m_albumEdit = new QLineEdit(this);
    form->addRow(tr("Title"), m_titleEdit);
    form->addRow(tr("Artist"), m_artistEdit);
    form->addRow(tr("Album"), m_albumEdit);
    layout->addLayout(form);

    auto *coverRow = new QHBoxLayout;
    m_coverPreview = new QLabel(this);
    m_coverPreview->setFixedSize(96, 96);
    m_coverPreview->setAlignment(Qt::AlignCenter);
    coverRow->addWidget(m_coverPreview);
    auto *coverButtons = new QVBoxLayout;
    auto *chooseButton = new QPushButton(tr("Choose cover…"), this);
    auto *removeButton = new QPushButton(tr("Remove cover"), this);
    coverButtons->addWidget(chooseButton);
    coverButtons->addWidget(removeButton);
    coverButtons->addStretch(1);
    coverRow->addLayout(coverButtons);
    layout->addLayout(coverRow);

    m_errorLabel = new QLabel(this);
    m_errorLabel->setStyleSheet(QStringLiteral("color:#E5534B;"));
    m_errorLabel->setWordWrap(true);
    m_errorLabel->hide();
    layout->addWidget(m_errorLabel);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *cancelButton = new QPushButton(tr("Cancel"), this);
    auto *saveButton = new QPushButton(tr("Save tags"), this);
    saveButton->setDefault(true);
    buttons->addWidget(cancelButton);
    buttons->addWidget(saveButton);
    layout->addLayout(buttons);

    moodify::AudioTags tags;
    QString error;
    if (moodify::readAudioTags(path, &tags, &error)) {
        m_titleEdit->setText(tags.title);
        m_artistEdit->setText(tags.artist);
        m_albumEdit->setText(tags.album);
        m_coverImage = tags.coverImage;
        m_coverMime = tags.coverMime;
        if (!m_coverImage.isEmpty()) {
            const QPixmap pixmap(m_coverImage);
            m_coverPreview->setPixmap(pixmap.isNull()
                                          ? QPixmap()
                                          : pixmap.scaled(96, 96, Qt::KeepAspectRatio,
                                                          Qt::SmoothTransformation));
        } else {
            m_coverPreview->setText(tr("No cover"));
        }
    } else {
        m_errorLabel->setText(error);
        m_errorLabel->show();
    }

    connect(chooseButton, &QPushButton::clicked, this, [this] { chooseCover(); });
    connect(removeButton, &QPushButton::clicked, this, [this] {
        m_coverImage.clear();
        m_coverMime.clear();
        m_replaceCover = true;
        m_coverPreview->setPixmap(QPixmap());
        m_coverPreview->setText(tr("No cover"));
    });
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(saveButton, &QPushButton::clicked, this, [this] { save(); });
}

void LocalTagDialog::chooseCover()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Choose cover art"), QString(),
        tr("Images (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    m_coverImage = file.readAll();
    const QString suffix = QFileInfo(path).suffix().toLower();
    m_coverMime = suffix == QLatin1String("png") ? QStringLiteral("image/png")
                    : suffix == QLatin1String("webp") ? QStringLiteral("image/webp")
                                                      : QStringLiteral("image/jpeg");
    m_replaceCover = true;
    const QPixmap pixmap(m_coverImage);
    m_coverPreview->setText(QString());
    m_coverPreview->setPixmap(pixmap.isNull()
                                  ? QPixmap()
                                  : pixmap.scaled(96, 96, Qt::KeepAspectRatio,
                                                  Qt::SmoothTransformation));
}

void LocalTagDialog::save()
{
    m_edited.title = m_titleEdit->text().trimmed();
    m_edited.artist = m_artistEdit->text().trimmed();
    m_edited.album = m_albumEdit->text().trimmed();
    m_edited.coverImage = m_coverImage;
    m_edited.coverMime = m_coverMime;

    QString error;
    if (!moodify::writeAudioTags(m_path, m_edited, m_replaceCover, &error)) {
        m_errorLabel->setText(error);
        m_errorLabel->show();
        return;
    }
    m_saved = true;
    accept();
}
