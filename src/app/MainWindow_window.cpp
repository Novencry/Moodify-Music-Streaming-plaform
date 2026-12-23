#include "MainWindow.h"

#include "AppContext.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "DiscordRemote.h"
#include "FullscreenPlayer.h"
#include "LyricsPage.h"
#include "NowPlayingPanel.h"
#include "NowPlayingSource.h"
#include "TitleBar.h"
#include "PlayerBar.h"
#include "PlayerController.h"
#include "ShortcutSettings.h"
#include "Theme.h"

#include <QApplication>
#include <QCursor>
#include <QImage>
#include <QLinearGradient>
#include <QMetaObject>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPainterPath>
#include <QRegion>
#include <QResizeEvent>
#include <QTextEdit>
#include <QThreadPool>
#include <QWindow>

#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#include <windowsx.h>
#endif

using namespace moodify;

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    setCompactLayout(width() < kWideLayoutWidth);

    // While a resize drag is in flight (this fires per drag tick), pause
    // the expensive per-frame work; m_resizeSettleTimer restores it once
    // the drag settles. Rebuilding the window mask, re-rendering the
    // player-bar shadow, and smooth-scaling the full-window backdrop on
    // every tick is what made dragging feel laggy/jumpy.
    m_resizing = true;
    if (m_playerBar && m_playerBar->graphicsEffect())
        m_playerBar->graphicsEffect()->setEnabled(false);
    if (m_resizeSettleTimer)
        m_resizeSettleTimer->start();

    // Rounded floating-window corners (cleared when maximized/fullscreen).
    // Prefer native DWM rounded corners (Windows 11): zero per-event cost.
    // The rasterized mask is only a fallback for older Windows, and is
    // skipped when the size hasn't actually changed.
    const bool wantRound = !isMaximized() && !isFullScreen();
    if (!m_nativeCornersTried) {
        m_nativeCornersTried = true;
        m_nativeCornersOk = applyNativeRoundedCorners(wantRound);
        if (m_nativeCornersOk) {
            m_nativeRounded = wantRound;
            clearMask();
        }
    }
    if (m_nativeCornersOk) {
        if (wantRound != m_nativeRounded) {
            applyNativeRoundedCorners(wantRound);
            m_nativeRounded = wantRound;
        }
    } else if (!wantRound) {
        clearMask();
        m_lastMaskSize = QSize();
    } else if (width() > 48 && height() > 48 && size() != m_lastMaskSize) {
        m_lastMaskSize = size();
        QPainterPath rounded;
        rounded.addRoundedRect(QRectF(rect()), 24, 24);
        setMask(QRegion(rounded.toFillPolygon().toPolygon()));
    }
    if (m_fullscreenPlayer && m_fullscreenPlayer->isVisible())
        m_fullscreenPlayer->setGeometry(rect());
    updateBackdrop();
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    if (Theme::minimal()) {
        painter.fillRect(rect(), Theme::background());
        return;
    }
    // Fast scaling while a resize drag is in flight; smooth again once settled.
    painter.setRenderHint(QPainter::SmoothPixmapTransform, !m_resizing);
    if (!m_backdrop.isNull() && !m_backdropOld.isNull() && m_backdropFadeProgress < 1.0) {


        painter.drawPixmap(rect(), m_backdropOld);
        painter.setOpacity(qBound<qreal>(0.0, m_backdropFadeProgress, 1.0));
        painter.drawPixmap(rect(), m_backdrop);
        painter.setOpacity(1.0);
    } else if (!m_backdrop.isNull()) {
        painter.drawPixmap(rect(), m_backdrop);
    } else {
        painter.fillRect(rect(), QColor("#12121A"));
    }
    QMainWindow::paintEvent(event);
}

void MainWindow::updateBackdrop()
{
    if (width() <= 0 || height() <= 0)
        return;
    if (m_backdropTimer)
        m_backdropTimer->start();
    else
        regenerateBackdrop();
}

// The song the window is dressed for: the Discord bot's during a Discord
// play, the local player's otherwise. Empty title: nothing playing.
Track MainWindow::shownTrack() const
{
    if (discordPlaying(m_context))
        return m_context.backend.discordRemote()->currentTrack();
    return m_context.playerController.hasTrack() ? m_context.playerController.currentTrack() : Track{};
}

void MainWindow::regenerateBackdrop()
{
    if (width() <= 0 || height() <= 0 || Theme::minimal())
        return;

    QString sourceKey;
    QImage source;
    if (const Track track = shownTrack(); !track.title.isEmpty()) {
        const QString artworkKey = ArtworkCache::keyFor(track);
        source = m_context.artworkCache.artworkImageFor(artworkKey);
        sourceKey = artworkKey + (source.isNull() ? QStringLiteral("|placeholder")
                                                  : QStringLiteral("|artwork"));
        if (source.isNull())
            source = Theme::coverFor(track, 256).toImage();
    }

    QSize target = size();
    const int kMaxBackdropDim = 480;
    if (qMax(target.width(), target.height()) > kMaxBackdropDim)
        target.scale(kMaxBackdropDim, kMaxBackdropDim, Qt::KeepAspectRatio);
    const qreal dpr = devicePixelRatioF();
    const QSize paintSize = size() * dpr;
    if (sourceKey == m_backdropSourceKey && paintSize == m_backdropForSize
        && !m_backdrop.isNull())
        return;
    m_backdropSourceKey = sourceKey;
    m_backdropForSize = paintSize;
    const quint64 generation = ++m_backdropGeneration;

    if (source.isNull()) {
        // Idle backdrop: saturated accent-tinted mesh (crimson -> violet ->
        // teal) instead of near-black, so the frosted panels read as glass
        // over color even before anything plays. The 24x24 source is
        // upscaled smoothly below, which is what blurs it.
        source = QImage(24, 24, QImage::Format_RGB32);
        QPainter painter(&source);
        QLinearGradient gradient(0, 0, 24, 24);
        gradient.setColorAt(0.0, Theme::accent().darker(155));
        gradient.setColorAt(0.45, QColor("#3D2560"));
        gradient.setColorAt(0.75, QColor("#1F4066"));
        gradient.setColorAt(1.0, QColor("#16424E"));
        painter.fillRect(source.rect(), gradient);
        painter.end();
    }

    m_backdropPool.start([source, target, paintSize, dpr, generation, sourceKey,
                          this]() {
        const QImage tiny = source.scaled(24, 24, Qt::KeepAspectRatioByExpanding,
                                          Qt::SmoothTransformation);
        const QImage full = tiny.scaled(target, Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation);
        QImage backdrop(target, QImage::Format_RGB32);
        QPainter painter(&backdrop);
        painter.drawImage(0, 0, full);
        // Pale artwork would otherwise turn the translucent panels light
        // under white text: darken until the brighter areas sit at a
        // readable luminance.
        QVector<double> luminances;
        luminances.reserve(tiny.width() * tiny.height());
        for (int y = 0; y < tiny.height(); ++y) {
            for (int x = 0; x < tiny.width(); ++x) {
                const QColor c = tiny.pixelColor(x, y);
                luminances.append(0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF());
            }
        }
        if (!luminances.isEmpty()) {
            std::sort(luminances.begin(), luminances.end());
            const double bright = luminances.at(luminances.size() * 8 / 10);
            // Android's BLUR_GRADIENT only clamps the gradient colors'
            // value to 0.58 and adds black 0.05; the wash here just keeps
            // the brightest areas readable through the glass panels, at
            // the cost of some artwork color on pale covers.
            constexpr double kTarget = 0.32;
            constexpr double kWash = 0.04;
            if (bright > kTarget) {
                const double alpha = qMin(0.72, (bright - kTarget) / (bright - kWash));
                painter.fillRect(backdrop.rect(), QColor(10, 10, 16, qRound(alpha * 255)));
            }
        }
        // Dark-mode wash: deepen the blurred artwork just enough for the
        // dark glass panels to stay readable while the artwork color
        // shows through (reference-style full-window backdrop). The
        // crossfade animation in paintEvent is unchanged.
        painter.fillRect(backdrop.rect(), QColor(10, 10, 16, 16));
        QLinearGradient wash(0, 0, 0, backdrop.height());
        wash.setColorAt(0.0, QColor(10, 10, 16, 14));
        wash.setColorAt(1.0, QColor(10, 10, 16, 5));
        painter.fillRect(backdrop.rect(), wash);
        painter.end();
        // Scale to the window here, off the UI thread, so each crossfade
        // frame is a 1:1 blit instead of two smooth full-window upscales.
        QImage scaled = backdrop.scaled(paintSize, Qt::IgnoreAspectRatio,
                                        Qt::SmoothTransformation);
        scaled.setDevicePixelRatio(dpr);

        QMetaObject::invokeMethod(
            this,
            [this, generation, sourceKey, scaled]() {
                if (generation != m_backdropGeneration)
                    return;
                const bool artworkChanged = sourceKey != m_backdropAppliedKey;
                if (artworkChanged && !m_backdrop.isNull() && m_backdropFade) {
                    // A new cover mid-fade blends the half-faded frame in as
                    // the outgoing layer instead of snapping.
                    if (m_backdropFade->state() == QAbstractAnimation::Running
                        && !m_backdropOld.isNull()) {
                        QPixmap blended = m_backdropOld;
                        {
                            QPainter blend(&blended);
                            blend.setOpacity(qBound<qreal>(0.0, m_backdropFadeProgress, 1.0));
                            blend.drawPixmap(0, 0, m_backdrop);
                        }
                        m_backdropOld = blended;
                    } else {
                        m_backdropOld = m_backdrop;
                    }
                    m_backdrop = QPixmap::fromImage(scaled);
                    m_backdropAppliedKey = sourceKey;
                    m_backdropFade->stop();
                    m_backdropFade->setStartValue(0.0);
                    m_backdropFade->setEndValue(1.0);
                    m_backdropFadeProgress = 0.0;
                    m_backdropFade->start();
                } else {
                    m_backdrop = QPixmap::fromImage(scaled);
                    m_backdropAppliedKey = sourceKey;
                    m_backdropFadeProgress = 1.0;
                    m_backdropOld = QPixmap();
                }
                update();
            },
            Qt::QueuedConnection);
    });
}

void MainWindow::applyTrackTheme()
{
    const Track track = shownTrack();
    if (track.title.isEmpty())
        return;
    const QString key = ArtworkCache::keyFor(track);
    // Apply the placeholder theme now and let artworkReady upgrade it: a
    // cover that never arrives (offline, 404) must not leave the previous
    // track's theme in place.
    const bool artworkLoaded = !m_context.artworkCache.artworkFor(key, 64).isNull();
    const QString applied = key + (artworkLoaded ? QStringLiteral("|artwork")
                                                 : QStringLiteral("|placeholder"));
    if (applied == m_themeAppliedKey)
        return;
    m_themeAppliedKey = applied;
    Theme::applyTrackTheme(track);
}

namespace {



Qt::Edges resizeEdgesFromPhysicalPoint(const RECT &windowRect, int x, int y, int scale)
{
    const int edge = 8 * scale;
    const int corner = 16 * scale;
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    const int relX = x - windowRect.left;
    const int relY = y - windowRect.top;
    const bool nearLeft = relX >= 0 && relX < corner;
    const bool nearRight = relX < width && relX >= width - corner;
    const bool nearTop = relY >= 0 && relY < corner;
    const bool nearBottom = relY < height && relY >= height - corner;

    Qt::Edges edges;
    if (nearLeft && nearTop)
        edges |= Qt::LeftEdge | Qt::TopEdge;
    else if (nearRight && nearTop)
        edges |= Qt::RightEdge | Qt::TopEdge;
    else if (nearLeft && nearBottom)
        edges |= Qt::LeftEdge | Qt::BottomEdge;
    else if (nearRight && nearBottom)
        edges |= Qt::RightEdge | Qt::BottomEdge;
    else {
        if (relX >= 0 && relX < edge)
            edges |= Qt::LeftEdge;
        if (relX < width && relX >= width - edge)
            edges |= Qt::RightEdge;
        if (relY >= 0 && relY < edge)
            edges |= Qt::TopEdge;
        if (relY < height && relY >= height - edge)
            edges |= Qt::BottomEdge;
    }
    return edges;
}


Qt::CursorShape cursorShapeForEdges(Qt::Edges edges)
{
    const bool left = edges.testFlag(Qt::LeftEdge);
    const bool right = edges.testFlag(Qt::RightEdge);
    const bool top = edges.testFlag(Qt::TopEdge);
    const bool bottom = edges.testFlag(Qt::BottomEdge);
    if ((left && top) || (right && bottom))
        return Qt::SizeFDiagCursor;
    if ((right && top) || (left && bottom))
        return Qt::SizeBDiagCursor;
    if (left || right)
        return Qt::SizeHorCursor;
    if (top || bottom)
        return Qt::SizeVerCursor;
    return Qt::ArrowCursor;
}

}

// Native Windows 11 rounded corners via DWMWA_WINDOW_CORNER_PREFERENCE.
// Loaded dynamically so older Windows builds simply fall back to the
// rasterized window mask in resizeEvent(). Returns false when unavailable.
bool MainWindow::applyNativeRoundedCorners(bool round)
{
#ifdef Q_OS_WIN
    using DwmSetWindowAttributeFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static const DwmSetWindowAttributeFn dwmSetWindowAttribute = [] {
        HMODULE lib = LoadLibraryW(L"dwmapi.dll");
        return lib ? reinterpret_cast<DwmSetWindowAttributeFn>(
                         GetProcAddress(lib, "DwmSetWindowAttribute"))
                   : nullptr;
    }();
    if (!dwmSetWindowAttribute)
        return false;
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd)
        return false;
    constexpr DWORD DWMWA_WINDOW_CORNER_PREFERENCE = 33;
    constexpr int DWMWCP_DONOTROUND = 1;
    constexpr int DWMWCP_ROUND = 2;
    const int preference = round ? DWMWCP_ROUND : DWMWCP_DONOTROUND;
    return SUCCEEDED(dwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE,
                                           &preference, sizeof(preference)));
#else
    Q_UNUSED(round);
    return false;
#endif
}

void MainWindow::enableNativeSnap()
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const LONG_PTR snapStyle =
        style | WS_THICKFRAME | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    if (snapStyle == style)
        return;
    SetWindowLongPtrW(hwnd, GWL_STYLE, snapStyle);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
                     | SWP_NOOWNERZORDER);
#endif
}

Qt::Edges MainWindow::resizeEdgesAt(const QPoint &globalPos) const
{
    if (!isVisible() || isMaximized() || isFullScreen())
        return Qt::Edges();

    const QRect windowRect = frameGeometry();
    if (!windowRect.contains(globalPos))
        return Qt::Edges();



    const int edge = 8;
    const int corner = 16;
    const int x = globalPos.x() - windowRect.left();
    const int y = globalPos.y() - windowRect.top();
    const int width = windowRect.width();
    const int height = windowRect.height();

    const bool nearLeft = x < corner;
    const bool nearRight = x >= width - corner;
    const bool nearTop = y < corner;
    const bool nearBottom = y >= height - corner;

    Qt::Edges edges;
    if (nearLeft && nearTop)
        edges |= Qt::LeftEdge | Qt::TopEdge;
    else if (nearRight && nearTop)
        edges |= Qt::RightEdge | Qt::TopEdge;
    else if (nearLeft && nearBottom)
        edges |= Qt::LeftEdge | Qt::BottomEdge;
    else if (nearRight && nearBottom)
        edges |= Qt::RightEdge | Qt::BottomEdge;
    else {
        if (x < edge)
            edges |= Qt::LeftEdge;
        if (x >= width - edge)
            edges |= Qt::RightEdge;
        if (y < edge)
            edges |= Qt::TopEdge;
        if (y >= height - edge)
            edges |= Qt::BottomEdge;
    }
    return edges;
}

void MainWindow::clearResizeCursor()
{
    if (m_resizeCursorActive) {
        QApplication::restoreOverrideCursor();
        m_resizeCursorActive = false;
        m_resizeCursorShape = Qt::ArrowCursor;
    }
}

void MainWindow::updateResizeCursor(Qt::Edges edges)
{
    if (edges == Qt::Edges()) {
        clearResizeCursor();
        return;
    }

    const Qt::CursorShape shape = cursorShapeForEdges(edges);
    if (!m_resizeCursorActive) {
        QApplication::setOverrideCursor(shape);
        m_resizeCursorActive = true;
        m_resizeCursorShape = shape;
    } else if (shape != m_resizeCursorShape) {
        QApplication::changeOverrideCursor(shape);
        m_resizeCursorShape = shape;
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // Customizable shortcuts (Settings -> Keyboard shortcuts). Plain
    // typing in text fields is never hijacked: unmodified sequences
    // only fire outside text entry, modified ones (Ctrl/Alt/Meta) always.
    if (event->type() == QEvent::KeyPress) {
        const auto *keyEvent = static_cast<const QKeyEvent *>(event);
        const Qt::KeyboardModifiers mods = keyEvent->modifiers()
            & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::ShiftModifier);
        const QKeySequence sequence(int(mods) | keyEvent->key());
        QWidget *focusWidget = qApp->focusWidget();
        const bool textEntry = focusWidget
            && (qobject_cast<QLineEdit *>(focusWidget) || qobject_cast<QTextEdit *>(focusWidget)
                || qobject_cast<QPlainTextEdit *>(focusWidget));
        const bool modified = (mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
            != Qt::NoModifier;
        // Settings is recording a shortcut: the keys are its input.
        const bool recording = qobject_cast<QKeySequenceEdit *>(focusWidget)
            || (focusWidget && qobject_cast<QKeySequenceEdit *>(focusWidget->parentWidget()));
        if (!recording && (!textEntry || modified)) {
            for (const moodify::ShortcutAction &action : moodify::shortcutActions()) {
                if (sequence != moodify::shortcutSequenceFor(action.id))
                    continue;
                PlayerController *player = &m_context.playerController;
                if (action.id == QLatin1String("playPause"))
                    player->togglePlay();
                else if (action.id == QLatin1String("nextTrack"))
                    player->next();
                else if (action.id == QLatin1String("previousTrack"))
                    player->previous();
                else if (action.id == QLatin1String("volumeUp"))
                    player->setVolume(player->volume() + 5);
                else if (action.id == QLatin1String("volumeDown"))
                    player->setVolume(player->volume() - 5);
                else if (action.id == QLatin1String("toggleMute"))
                    player->toggleMute();
                else if (action.id == QLatin1String("toggleShuffle"))
                    player->toggleShuffle();
                else if (action.id == QLatin1String("searchFocus")) {
                    m_titleBar->searchEdit()->setFocus();
                    m_titleBar->searchEdit()->selectAll();
                } else if (action.id == QLatin1String("lyricsToggle")) {
                    if (m_lyricsPage && m_stack->currentWidget() == m_lyricsPage)
                        closeLyrics();
                    else
                        openLyrics();
                } else if (action.id == QLatin1String("queueToggle")) {
                    if (m_rightPanel->isQueueViewShown())
                        m_rightPanel->hide();
                    else {
                        m_rightPanel->show();
                        m_rightPanel->showQueueView();
                    }
                } else if (action.id == QLatin1String("miniPlayer"))
                    toggleMiniPlayer();
                else if (action.id == QLatin1String("fullscreen"))
                    toggleFullscreen();
                return true;
            }
        }
    }
    if (watched == m_rightPanel
        && (event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent))
        syncCompactPanels();
    if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress) {
        if (auto *widget = qobject_cast<QWidget *>(watched);
            widget && widget->window() == this) {
            const auto *mouse = static_cast<const QMouseEvent *>(event);
            const Qt::Edges edges = resizeEdgesAt(mouse->globalPosition().toPoint());

            if (event->type() == QEvent::MouseButtonPress
                && mouse->button() == Qt::LeftButton && edges != Qt::Edges()) {
                clearResizeCursor();
                if (QWindow *handle = windowHandle()) {
                    handle->startSystemResize(edges);
                    return true;
                }
            } else if (event->type() == QEvent::MouseMove && mouse->buttons() == Qt::NoButton) {
                updateResizeCursor(edges);
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool MainWindow::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN




    if (eventType == QByteArrayLiteral("windows_generic_MSG") && isVisible()
        && !isMaximized() && !isFullScreen()) {
        const MSG *msg = static_cast<const MSG *>(message);
        const bool resizeMessage = msg->hwnd && (msg->message == WM_NCHITTEST
                                                  || msg->message == WM_NCLBUTTONDOWN
                                                  || msg->message == WM_LBUTTONDOWN
                                                  || msg->message == WM_MOUSEMOVE
                                                  || msg->message == WM_SETCURSOR);



        const HWND top = resizeMessage ? reinterpret_cast<HWND>(winId()) : nullptr;
        const bool ours = resizeMessage
                          && (msg->hwnd == top || GetAncestor(msg->hwnd, GA_ROOT) == top);
        if (resizeMessage && !ours && msg->message == WM_MOUSEMOVE) {


            clearResizeCursor();
        }
        if (ours) {
            RECT windowRect;
            if (GetWindowRect(top, &windowRect)) {
                const int scale = qMax(1, qRound(devicePixelRatioF()));

                if (msg->message == WM_NCHITTEST) {
                    const int x = GET_X_LPARAM(msg->lParam);
                    const int y = GET_Y_LPARAM(msg->lParam);
                    const POINT point{x, y};
                    if (PtInRect(&windowRect, point)) {
                        const Qt::Edges edges =
                            resizeEdgesFromPhysicalPoint(windowRect, x, y, scale);
                        qintptr hit = HTCLIENT;
                        if (edges.testFlag(Qt::LeftEdge) && edges.testFlag(Qt::TopEdge))
                            hit = HTTOPLEFT;
                        else if (edges.testFlag(Qt::RightEdge) && edges.testFlag(Qt::TopEdge))
                            hit = HTTOPRIGHT;
                        else if (edges.testFlag(Qt::LeftEdge) && edges.testFlag(Qt::BottomEdge))
                            hit = HTBOTTOMLEFT;
                        else if (edges.testFlag(Qt::RightEdge) && edges.testFlag(Qt::BottomEdge))
                            hit = HTBOTTOMRIGHT;
                        else if (edges.testFlag(Qt::LeftEdge))
                            hit = HTLEFT;
                        else if (edges.testFlag(Qt::RightEdge))
                            hit = HTRIGHT;
                        else if (edges.testFlag(Qt::TopEdge))
                            hit = HTTOP;
                        else if (edges.testFlag(Qt::BottomEdge))
                            hit = HTBOTTOM;

                        if (hit != HTCLIENT) {
                            *result = hit;
                            return true;
                        }
                    }
                } else if (msg->message == WM_NCLBUTTONDOWN
                           || msg->message == WM_LBUTTONDOWN) {




                    POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
                    if (msg->message == WM_LBUTTONDOWN) {

                        if (!ClientToScreen(msg->hwnd, &point))
                            return false;
                    }
                    if (PtInRect(&windowRect, point)) {
                        const Qt::Edges edges = resizeEdgesFromPhysicalPoint(
                            windowRect, point.x, point.y, scale);
                        if (edges != Qt::Edges()) {
                            clearResizeCursor();
                            if (QWindow *handle = windowHandle())
                                handle->startSystemResize(edges);
                            return true;
                        }
                    }
                } else if (msg->message == WM_MOUSEMOVE) {





                    if (!(msg->wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1
                                         | MK_XBUTTON2))) {
                        POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
                        if (ClientToScreen(msg->hwnd, &point)) {
                            if (PtInRect(&windowRect, point)) {
                                updateResizeCursor(resizeEdgesFromPhysicalPoint(
                                    windowRect, point.x, point.y, scale));
                            } else {
                                clearResizeCursor();
                            }
                        }
                    }
                } else if (msg->message == WM_SETCURSOR) {




                    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
                        POINT point;
                        if (GetCursorPos(&point) && PtInRect(&windowRect, point)) {
                            const Qt::Edges edges = resizeEdgesFromPhysicalPoint(
                                windowRect, point.x, point.y, scale);
                            if (edges != Qt::Edges()) {
                                const Qt::CursorShape shape = cursorShapeForEdges(edges);
                                const LPCTSTR cursorName =
                                    shape == Qt::SizeHorCursor ? IDC_SIZEWE
                                    : shape == Qt::SizeVerCursor ? IDC_SIZENS
                                    : shape == Qt::SizeFDiagCursor ? IDC_SIZENWSE
                                                                 : IDC_SIZENESW;
                                if (HCURSOR cursor = LoadCursor(nullptr, cursorName))
                                    SetCursor(cursor);
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return false;
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    if (eventType == QByteArrayLiteral("windows_generic_MSG")) {
        MSG *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCCALCSIZE) {
            // The whole window is client area: the sizing frame added by
            // enableNativeSnap() stays invisible. Maximized, Windows hangs
            // that frame off the monitor, so the client is the work area.
            if (msg->wParam == TRUE && IsZoomed(msg->hwnd)) {
                auto *params = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
                MONITORINFO monitor{};
                monitor.cbSize = sizeof(monitor);
                if (GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST),
                                    &monitor))
                    params->rgrc[0] = monitor.rcWork;
            }
            *result = 0;
            return true;
        }
        if (msg->message == WM_NCHITTEST && !isMaximized() && !isFullScreen()) {
            RECT windowRect;
            GetWindowRect(reinterpret_cast<HWND>(winId()), &windowRect);
            const int x = GET_X_LPARAM(msg->lParam);
            const int y = GET_Y_LPARAM(msg->lParam);
            const int scale = qMax(1, qRound(devicePixelRatioF()));
            const int border = 8 * scale;
            const int corner = 16 * scale;
            const int width = windowRect.right - windowRect.left;
            const int height = windowRect.bottom - windowRect.top;
            const int relX = x - windowRect.left;
            const int relY = y - windowRect.top;
            const bool nearLeft = relX >= 0 && relX < corner;
            const bool nearRight = relX < width && relX >= width - corner;
            const bool nearTop = relY >= 0 && relY < corner;
            const bool nearBottom = relY < height && relY >= height - corner;
            if (nearLeft && nearTop)
                *result = HTTOPLEFT;
            else if (nearRight && nearTop)
                *result = HTTOPRIGHT;
            else if (nearLeft && nearBottom)
                *result = HTBOTTOMLEFT;
            else if (nearRight && nearBottom)
                *result = HTBOTTOMRIGHT;
            else if (relX >= 0 && relX < border)
                *result = HTLEFT;
            else if (relX < width && relX >= width - border)
                *result = HTRIGHT;
            else if (relY >= 0 && relY < border)
                *result = HTTOP;
            else if (relY < height && relY >= height - border)
                *result = HTBOTTOM;
            else
                return QMainWindow::nativeEvent(eventType, message, result);
            return true;
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}
