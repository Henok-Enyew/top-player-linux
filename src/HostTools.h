#pragma once

#include <QString>

// Finds the command-line tools the player runs (yt-dlp, ffmpeg).
//
// In the Flatpak these are small wrappers in /app/bin that run the system's
// own tool through flatpak-spawn --host, so they keep up with the
// distribution's updates (yt-dlp needs that often). A wrapper only counts if
// the tool is installed on the system.
namespace HostTools {

// True when running inside a Flatpak sandbox.
bool inFlatpak();
#ifdef Q_OS_MACOS
// Puts the tools that come inside the app (Contents/Helpers) first on $PATH,
// for find() and for everything the player starts: mpv's own YouTube support
// runs yt-dlp, and yt-dlp runs ffmpeg and its JavaScript runtime. An app
// opened from Finder is given a bare $PATH, so Homebrew's folders are added
// at the end: a build without helpers of its own finds the tools there.
// Call once the application object exists.
void useBundledTools();
// The folder those tools are in, or empty if the player has none of its own.
QString bundledToolsDir();
#endif
// The path of `name` to run, or empty if it isn't available.
QString find(const QString &name);
// True if the system (outside the Flatpak, if in it) has a program `name`,
// e.g. one that yt-dlp runs itself.
bool hostHas(const QString &name);
// The real path of a file or folder picked through the Flatpak's file chooser
// portal, which hands out /run/user/<uid>/doc/<id>/<name> paths: those work
// only while the portal keeps them, and mean nothing to the user. Other
// paths come back as they are.
QString realPath(const QString &path);

} // namespace HostTools
