#include "MacWindow.h"

#include <QByteArray>
#include <QGuiApplication>
#include <QRect>
#include <QRectF>
#include <QVariant>
#include <QWindow>

#import <AppKit/AppKit.h>

#include <cmath>

namespace {

NSWindow *nativeWindow(QWindow *window)
{
    // Only Cocoa's windows are NSViews (the tests run on "offscreen").
    if (!window || !window->handle() || QGuiApplication::platformName() != QLatin1String("cocoa"))
        return nil;
    // A top-level QWindow's id is its NSView.
    NSView *view = (__bridge NSView *)reinterpret_cast<void *>(window->winId());
    return view.window;
}

constexpr NSWindowButton kTrafficLights[] = {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};

// The rectangle the visible traffic lights take in the window, origin at its
// top left as Qt has it; empty if none shows.
QRectF trafficLightsRect(NSWindow *native)
{
    NSRect all = NSZeroRect;
    for (NSWindowButton which : kTrafficLights) {
        NSButton *button = [native standardWindowButton:which];
        if (!button || button.hidden)
            continue;
        const NSRect frame = [button convertRect:button.bounds toView:nil];
        all = NSIsEmptyRect(all) ? frame : NSUnionRect(all, frame);
    }
    if (NSIsEmptyRect(all))
        return {};
    return QRectF(NSMinX(all), NSHeight(native.frame) - NSMaxY(all), NSWidth(all), NSHeight(all));
}

NSString *const kBackdrop = @"TopPlayerBackdrop";

// The view setBackdrop() put under the content, if there is one.
NSVisualEffectView *backdropOf(NSWindow *native)
{
    for (NSView *view in native.contentView.superview.subviews) {
        if ([view isKindOfClass:NSVisualEffectView.class] && [view.identifier isEqualToString:kBackdrop])
            return static_cast<NSVisualEffectView *>(view);
    }
    return nil;
}

} // namespace

namespace MacWindow {

void adoptTitleBar(QWindow *window)
{
    NSWindow *native = nativeWindow(window);
    if (!native)
        return;
    native.titleVisibility = NSWindowTitleHidden;
}

int titleBarHeight(QWindow *window)
{
    NSWindow *native = nativeWindow(window);
    if (!native || !(native.styleMask & NSWindowStyleMaskTitled))
        return 0;
    // What the frame adds above the area the system leaves to the content.
    const CGFloat height = NSHeight(native.frame) - NSMaxY(native.contentLayoutRect);
    return static_cast<int>(std::lround(height));
}

int trafficLightsWidth(QWindow *window)
{
    NSWindow *native = nativeWindow(window);
    if (!native)
        return 0;
    const QRectF lights = trafficLightsRect(native);
    return lights.isEmpty() ? 0 : static_cast<int>(std::lround(lights.right() + lights.left()));
}

void setTrafficLightsVisible(QWindow *window, bool visible)
{
    NSWindow *native = nativeWindow(window);
    if (!native)
        return;
    for (NSWindowButton which : kTrafficLights)
        [native standardWindowButton:which].hidden = !visible;
}

bool setFloating(QWindow *window, bool on)
{
    NSWindow *native = nativeWindow(window);
    if (!native)
        return false;
    native.level = on ? NSFloatingWindowLevel : NSNormalWindowLevel;
    return true;
}

bool setOnAllSpaces(QWindow *window, bool on)
{
    NSWindow *native = nativeWindow(window);
    if (!native)
        return false;
    NSWindowCollectionBehavior behavior = native.collectionBehavior;
    if (on) {
        // (The two exclude each other: AppKit throws if both are set.)
        behavior &= ~NSWindowCollectionBehaviorMoveToActiveSpace;
        behavior |= NSWindowCollectionBehaviorCanJoinAllSpaces;
    } else {
        behavior &= ~NSWindowCollectionBehaviorCanJoinAllSpaces;
    }
    native.collectionBehavior = behavior;
    return true;
}

void titleBarDoubleClicked(QWindow *window)
{
    NSWindow *native = nativeWindow(window);
    if (!native)
        return;
    NSString *action = [NSUserDefaults.standardUserDefaults stringForKey:@"AppleActionOnDoubleClick"];
    if ([action isEqualToString:@"None"])
        return;
    if ([action isEqualToString:@"Minimize"])
        [native performMiniaturize:nil];
    else
        [native performZoom:nil];
}

void zoom(QWindow *window)
{
    [nativeWindow(window) performZoom:nil];
}

void setBackdrop(QWindow *window, const QRect &area)
{
    NSWindow *native = nativeWindow(window);
    NSView *content = native.contentView;
    if (!content.superview)
        return;
    NSVisualEffectView *backdrop = backdropOf(native);
    if (area.isEmpty()) {
        backdrop.hidden = YES;
        return;
    }
    if (!backdrop) {
        backdrop = [[NSVisualEffectView alloc] initWithFrame:NSZeroRect];
        backdrop.identifier = kBackdrop;
        backdrop.material = NSVisualEffectMaterialSidebar;
        backdrop.blendingMode = NSVisualEffectBlendingModeBehindWindow;
        // As the system's sidebars: plain while another app is in front.
        backdrop.state = NSVisualEffectStateFollowsWindowActiveState;
        [content.superview addSubview:backdrop positioned:NSWindowBelow relativeTo:content];
    }
    // (Qt's view counts down from the top, the frame around it up from the bottom.)
    backdrop.frame = [content convertRect:NSMakeRect(area.x(), area.y(), area.width(), area.height()) toView:content.superview];
    backdrop.hidden = NO;
}

// Where the backdrop shows, in the content's coordinates ("x,y WxH"); nothing if nowhere.
static QVariant backdropRect(NSWindow *native)
{
    NSVisualEffectView *backdrop = backdropOf(native);
    if (!backdrop || backdrop.hidden)
        return {};
    const NSRect at = [native.contentView convertRect:backdrop.frame fromView:backdrop.superview];
    return QStringLiteral("%1,%2 %3x%4").arg(NSMinX(at)).arg(NSMinY(at)).arg(NSWidth(at)).arg(NSHeight(at));
}

QVariantMap describe(QWindow *window)
{
    NSWindow *native = nativeWindow(window);
    if (!native)
        return {};
    const QRectF lights = trafficLightsRect(native);
    return {
        {QStringLiteral("titled"), bool(native.styleMask & NSWindowStyleMaskTitled)},
        {QStringLiteral("fullSizeContent"), bool(native.styleMask & NSWindowStyleMaskFullSizeContentView)},
        {QStringLiteral("resizable"), bool(native.styleMask & NSWindowStyleMaskResizable)},
        {QStringLiteral("titleHidden"), native.titleVisibility == NSWindowTitleHidden},
        {QStringLiteral("titleBarTransparent"), bool(native.titlebarAppearsTransparent)},
        {QStringLiteral("titleBarHeight"), titleBarHeight(window)},
        {QStringLiteral("trafficLights"), lights.isEmpty() ? QVariant() : QVariant(lights)},
        {QStringLiteral("level"), static_cast<int>(native.level)},
        {QStringLiteral("onAllSpaces"), bool(native.collectionBehavior & NSWindowCollectionBehaviorCanJoinAllSpaces)},
        {QStringLiteral("opaque"), bool(native.opaque)},
        {QStringLiteral("backdrop"), backdropRect(native)},
    };
}

QString viewClassAt(QWindow *window, const QPointF &pos)
{
    NSWindow *native = nativeWindow(window);
    NSView *frame = native.contentView.superview;
    if (!frame)
        return {};
    // hitTest: takes a point in the coordinates of the view's superview; the
    // frame view has none, and its own are the window's, origin bottom left.
    NSView *hit = [frame hitTest:NSMakePoint(pos.x(), NSHeight(native.frame) - pos.y())];
    return hit ? QString::fromNSString(hit.className) : QString();
}

QImage grabFrame(QWindow *window)
{
    NSWindow *native = nativeWindow(window);
    NSView *frame = native.contentView.superview;
    if (!frame)
        return {};
    NSBitmapImageRep *bitmap = [frame bitmapImageRepForCachingDisplayInRect:frame.bounds];
    if (!bitmap)
        return {};
    [frame cacheDisplayInRect:frame.bounds toBitmapImageRep:bitmap];
    NSData *png = [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    QImage image = QImage::fromData(QByteArray::fromNSData(png), "PNG");
    image.setDevicePixelRatio(native.backingScaleFactor);
    return image;
}

} // namespace MacWindow
