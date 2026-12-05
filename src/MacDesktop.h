#pragma once

#include <QString>
#include <QStringList>

// The macOS desktop around the player: Finder. Compiled on macOS only.
namespace MacDesktop {

// False in a process without windows on the screen (the tests, which run on
// Qt's "offscreen"): nothing here reaches for the user's desktop then.
bool isAvailable();

// Brings Finder forward with `files` selected in their folder (a folder
// among them is selected in the one it is in). False if none of them exist.
bool showInFinder(const QStringList &files);

// The app the user is working in right now, by bundle identifier
// ("com.apple.finder"). For tests/playcheck.
QString frontmostApp();

} // namespace MacDesktop
