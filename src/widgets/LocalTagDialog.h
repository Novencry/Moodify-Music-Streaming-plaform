#pragma once

#include "TagEditor.h"

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;

// Edits title/artist/album/cover of one local audio file (MP3/FLAC via
// TagEditor). Saving writes the tags atomically; the caller persists the
// edited metadata into the library via editedTags().
class LocalTagDialog : public QDialog
{
    Q_OBJECT
public:
    explicit LocalTagDialog(const QString &path, QWidget *parent = nullptr);

    bool wasSaved() const { return m_saved; }
    const moodify::AudioTags &editedTags() const { return m_edited; }

private:
    void chooseCover();
    void save();

    QString m_path;
    QLineEdit *m_titleEdit = nullptr;
    QLineEdit *m_artistEdit = nullptr;
    QLineEdit *m_albumEdit = nullptr;
    QLabel *m_coverPreview = nullptr;
    QLabel *m_errorLabel = nullptr;
    QByteArray m_coverImage;
    QString m_coverMime;
    bool m_replaceCover = false;
    bool m_saved = false;
    moodify::AudioTags m_edited;
};
