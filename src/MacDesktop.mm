#include "MacDesktop.h"

#include <QFileInfo>
#include <QGuiApplication>

#import <AppKit/AppKit.h>

namespace MacDesktop {

bool isAvailable()
{
    return QGuiApplication::platformName() == QLatin1String("cocoa");
}

bool showInFinder(const QStringList &files)
{
    if (!isAvailable())
        return false;
    NSMutableArray<NSURL *> *urls = [NSMutableArray array];
    for (const QString &file : files) {
        const QFileInfo info(file);
        if (info.exists())
            [urls addObject:[NSURL fileURLWithPath:info.absoluteFilePath().toNSString()]];
    }
    if (urls.count == 0)
        return false;
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:urls];
    return true;
}

QString frontmostApp()
{
    return QString::fromNSString(NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier);
}

} // namespace MacDesktop
