#pragma once

#include <QImage>
#include <QPointF>
#include <QString>
#include <QVariantMap>

class QRect;
class QWindow;

// The macOS window around the player. There the window keeps the system's
// frame (its traffic-light buttons, rounded corners, shadow and resizing at
// the edges) and the player's own title bar is laid out under a title bar
// that has been made see-through. Compiled on macOS only.
namespace MacWindow {

// Hides the system title bar's own text: the player's title bar shows the
// title, and the window keeps its name for Mission Control and the Window
// menu. Call when the window is shown, and again after its flags change.
void adoptTitleBar(QWindow *window);

// Height of the system's title bar, in points: what the player's title bar
// takes so the traffic lights sit in its middle. 0 if not known yet.
int titleBarHeight(QWindow *window);

// How far the traffic lights reach from the window's left edge, with the
// same gap after them as before them: where the title bar's content starts.
int trafficLightsWidth(QWindow *window);

// Shows or hides the three buttons (hidden in the mini player, which is the
// picture and nothing else).
void setTrafficLightsVisible(QWindow *window, bool visible);

// Keeps the window above the windows of every app (the floating level, as
// picture-in-picture players have), or back among them. False if there is
// no such window.
bool setFloating(QWindow *window, bool on);
// Shows the window on every desktop (Space), or only on its own again.
bool setOnAllSpaces(QWindow *window, bool on);

// What a double click on a title bar does, as chosen in System Settings >
// Desktop & Dock: zooms the window, minimizes it, or nothing.
void titleBarDoubleClicked(QWindow *window);
// The Window menu's Zoom: to the size that fits the content, and back.
void zoom(QWindow *window);
// Puts the system's sidebar material, what is behind the window seen
// blurred, under `area` of the window's content (in its coordinates); an
// empty `area` takes it away. It shows only where the content is painted
// see-through, which takes a window made with Qt::WA_TranslucentBackground.
void setBackdrop(QWindow *window, const QRect &area);

// For the tests and tests/playcheck: the window as the system knows it.
// "titled", "fullSizeContent", "titleHidden", "titleBarTransparent",
// "titleBarHeight", "trafficLights" (their rectangle, top-left origin, in
// points; null when hidden), "level", "onAllSpaces".
QVariantMap describe(QWindow *window);
// The class of the view the system would hand a click at `pos` (window
// coordinates, top-left origin): Qt's ("QNSView") where the player gets it,
// one of AppKit's where the system keeps it for itself.
QString viewClassAt(QWindow *window, const QPointF &pos);
// The window's frame as AppKit draws it: the traffic lights and whatever
// else the system puts around the content. The content itself (drawn by Qt)
// may come out empty; take that from QWidget::grab().
QImage grabFrame(QWindow *window);

} // namespace MacWindow
