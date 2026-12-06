#pragma once

#include "Track.h"

#include <QPoint>
#include <QString>

class QWidget;


namespace TrackMenus {



void show(QWidget *parent, const Track &track, const QPoint &globalPosition,
          int queueIndex = -1, int localPlaylistId = -1);

}
