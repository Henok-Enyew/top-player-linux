#include "MacDesktop.h"

#include <QFileInfo>
#include <QGuiApplication>

#import <AppKit/AppKit.h>

#include <algorithm>

namespace {

NSArray<NSURL *> *existing(const QStringList &files)
{
    NSMutableArray<NSURL *> *urls = [NSMutableArray array];
    for (const QString &file : files) {
        const QFileInfo info(file);
        if (info.exists())
            [urls addObject:[NSURL fileURLWithPath:info.absoluteFilePath().toNSString()]];
    }
    return urls;
}

NSSharingService *mailService()
{
    return [NSSharingService sharingServiceNamed:NSSharingServiceNameComposeEmail];
}

// Kept while its sheet is up.
NSSharingServicePicker *shownPicker = nil;

} // namespace

namespace MacDesktop {

bool isAvailable()
{
    return QGuiApplication::platformName() == QLatin1String("cocoa")
        && qEnvironmentVariable("TOPPLAYER_DESKTOP") != QLatin1String("off");
}

bool showInFinder(const QStringList &files)
{
    if (!isAvailable())
        return false;
    NSArray<NSURL *> *urls = existing(files);
    if (urls.count == 0)
        return false;
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:urls];
    return true;
}

bool canComposeEmail(const QStringList &files)
{
    NSArray<NSURL *> *urls = existing(files);
    return isAvailable() && urls.count > 0 && [mailService() canPerformWithItems:urls];
}

bool composeEmail(const QStringList &files)
{
    if (!canComposeEmail(files))
        return false;
    [mailService() performWithItems:existing(files)];
    return true;
}

QString telegramDesktop()
{
    if (!isAvailable())
        return {};
    // From telegram.org, and from the App Store.
    for (NSString *identifier in @[@"com.tdesktop.Telegram", @"org.telegram.desktop"]) {
        NSURL *app = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:identifier];
        if (NSString *program = app ? [NSBundle bundleWithURL:app].executablePath : nil)
            return QString::fromNSString(program);
    }
    return {};
}

bool hasTelegramForMac()
{
    return isAvailable() && [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:@"ru.keepcoder.Telegram"] != nil;
}

bool showShareSheet(const QStringList &files)
{
    NSArray<NSURL *> *urls = existing(files);
    NSWindow *window = NSApp.mainWindow ? NSApp.mainWindow : NSApp.keyWindow;
    if (!isAvailable() || urls.count == 0 || !window)
        return false;
    // Once the menu that asked for it has closed.
    dispatch_async(dispatch_get_main_queue(), ^{
        NSView *view = window.contentView;
        NSPoint at = [view convertPoint:window.mouseLocationOutsideOfEventStream fromView:nil];
        at.x = std::clamp(at.x, NSMinX(view.bounds), NSMaxX(view.bounds) - 1);
        at.y = std::clamp(at.y, NSMinY(view.bounds), NSMaxY(view.bounds) - 1);
        shownPicker = [[NSSharingServicePicker alloc] initWithItems:urls];
        [shownPicker showRelativeToRect:NSMakeRect(at.x, at.y, 1, 1) ofView:view preferredEdge:NSRectEdgeMinY];
    });
    return true;
}

QColor accentColor()
{
    NSColor *accent = isAvailable() ? [NSColor.controlAccentColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace] : nil;
    if (!accent)
        return QColor(0x00, 0x7A, 0xFF);
    return QColor::fromRgbF(float(accent.redComponent), float(accent.greenComponent), float(accent.blueComponent));
}

void onAccentChanged(const std::function<void()> &changed)
{
    if (!isAvailable())
        return;
    // (Kept for the life of the app.)
    static NSMutableArray *observers = [NSMutableArray array];
    [observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:NSSystemColorsDidChangeNotification
                                                                         object:nil
                                                                          queue:NSOperationQueue.mainQueue
                                                                     usingBlock:^(NSNotification *) {
                                                                         changed();
                                                                     }]];
}

bool chooseMenuItem(const QString &menu, const QString &item)
{
    NSMenu *submenu = menu.isEmpty() ? NSApp.mainMenu.itemArray.firstObject.submenu
                                     : [NSApp.mainMenu itemWithTitle:menu.toNSString()].submenu;
    const NSInteger index = submenu ? [submenu indexOfItemWithTitle:item.toNSString()] : -1;
    if (index < 0)
        return false;
    [submenu performActionForItemAtIndex:index];
    return true;
}

QStringList menuBar()
{
    QStringList menus;
    for (NSMenuItem *top in NSApp.mainMenu.itemArray) {
        if (top.hidden)
            continue;
        QStringList items;
        for (NSMenuItem *item in top.submenu.itemArray) {
            if (item.hidden)
                continue;
            if (item.separatorItem) {
                items.append(QStringLiteral("-"));
                continue;
            }
            QString text = QString::fromNSString(item.title);
            if (item.submenu)
                text += QStringLiteral(" >");
            if (item.keyEquivalent.length > 0) {
                QString key;
                const NSEventModifierFlags flags = item.keyEquivalentModifierMask;
                if (flags & NSEventModifierFlagControl)
                    key += QStringLiteral("ctrl-");
                if (flags & NSEventModifierFlagOption)
                    key += QStringLiteral("opt-");
                if (flags & NSEventModifierFlagShift)
                    key += QStringLiteral("shift-");
                if (flags & NSEventModifierFlagCommand)
                    key += QStringLiteral("cmd-");
                text += QStringLiteral(" [%1%2]").arg(key, QString::fromNSString(item.keyEquivalent));
            }
            items.append(text);
        }
        menus.append(QString::fromNSString(top.submenu.title) + QStringLiteral(": ") + items.join(QStringLiteral(" | ")));
    }
    return menus;
}

QString frontmostApp()
{
    return QString::fromNSString(NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier);
}

QStringList windowClasses()
{
    QStringList classes;
    for (NSWindow *window in NSApp.windows) {
        if (window.visible)
            classes.append(QString::fromNSString(NSStringFromClass(window.class)));
    }
    return classes;
}

} // namespace MacDesktop
