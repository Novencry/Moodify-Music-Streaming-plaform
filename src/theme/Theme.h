#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QPixmap>
#include <QString>

struct Track;



namespace Theme {

QColor green();
QColor background();
QColor surface();
QColor card();
QColor hover();
QColor muted();
QColor text();


void applyTrackTheme(const Track &track);
void setAccent(const QColor &accent);
QColor accent();

QString styleSheet();

QIcon icon(const QString &name, const QColor &color = QColor(Qt::white), int size = 20);
QPixmap iconPixmap(const QString &name, const QColor &color = QColor(Qt::white), int size = 20);

QPixmap cover(const QString &key, const QColor &color1, const QColor &color2, int size);
QPixmap coverFor(const Track &track, int size);
QPixmap avatar(const QString &name, const QColor &color1, const QColor &color2, int size);

QFont font(int pixelSize, QFont::Weight weight = QFont::Normal);
QString initials(const QString &text);

}
