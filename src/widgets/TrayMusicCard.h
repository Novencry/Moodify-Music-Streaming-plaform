// From Uiverse.io by Vosoone - https://uiverse.io/Vosoone/orange-dog-20
// MIT License, Copyright (c) Vosoone (Vosoone)
#pragma once

#include "Track.h"

#include <QWidget>

class CoverWidget;
class QLabel;
class QPushButton;
class TrayProgressWidget;
class TrayVolumeBarsWidget;

// Animated mini-player card shown as the system-tray popup, adapted from
// the Uiverse HTML/CSS card above and restyled monochrome on a blurred
// background: dark frosted-glass fill (native Windows blur behind the
// window, white outline), scaled down from the source's 420px to 320px
// wide for the tray, artwork, solid-white black-outlined bouncing volume
// bars while playing, elapsed/remaining times, a hollow-track progress bar
// with a white fill and shadowed handle, and circular
// previous/play-pause/next controls. Painting follows this codebase's
// widget conventions (QPainter + QVariantAnimation, animation only while
// visible and playing); the fake 45s CSS timer is replaced by the real
// PlayerController position/duration, clicks on the progress bar seek,
// and the trailing radar button (inert in the source) opens the main
// window, as does clicking the artwork.
class TrayMusicCard : public QWidget
{
    Q_OBJECT
public:
    explicit TrayMusicCard(QWidget *parent = nullptr);

    // Hide as a deliberate close (tray toggle, outside click, Escape,
    // open-app), as opposed to Qt::Popup's automatic close when the
    // window loses activation. The distinction lets the tray toggle
    // tell "the user clicked the tray icon and Windows auto-closed the
    // popup" (stay closed) from a fresh tray click (open).
    void hideExplicit();
    // True (once) if the card was auto-closed within the last 400ms by
    // the same tray click now being handled; consumes that record.
    bool consumeAutoHide();

signals:
    void openAppRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setTrack(const Track &track);
    void setPlaying(bool playing);
    void setPosition(int positionMs, int durationMs);
    void updateBarsAnimation();

    CoverWidget *m_cover = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_artist = nullptr;
    QLabel *m_elapsed = nullptr;
    QLabel *m_remaining = nullptr;
    QPushButton *m_playPause = nullptr;
    TrayVolumeBarsWidget *m_bars = nullptr;
    TrayProgressWidget *m_progress = nullptr;

    bool m_playing = false;
    int m_durationMs = 0;
    bool m_explicitHide = false;
    qint64 m_lastAutoHideMs = 0;
};
