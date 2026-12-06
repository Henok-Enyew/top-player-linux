#pragma once

#include <QColor>
#include <QString>
#include <QStringList>

#include <functional>

// The macOS desktop around the player: Finder, Mail, the share sheet.
// Compiled on macOS only.
namespace MacDesktop {

// False in a process without windows on the screen (the tests, which run on
// Qt's "offscreen"), and when $TOPPLAYER_DESKTOP is "off" (a test that
// shares files, run on the screen): nothing here reaches for the user's
// desktop then, and no app of theirs is opened.
bool isAvailable();

// Brings Finder forward with `files` selected in their folder (a folder
// among them is selected in the one it is in). False if none of them exist.
bool showInFinder(const QStringList &files);

// Opens a new message with `files` attached, in Mail or the mail app set in
// its place. False if no mail app is set up to take them.
bool composeEmail(const QStringList &files);
bool canComposeEmail(const QStringList &files);

// Telegram Desktop's program, which takes a file to send on its command
// line as on Linux ("-sendpath"); empty if it is not installed.
QString telegramDesktop();
// True if Telegram for macOS is installed. It takes files only through the
// system's share sheet.
bool hasTelegramForMac();

// Opens the system's share sheet for `files` at the pointer, over the
// player's window: AirDrop, Mail, Messages, Notes and the apps that add
// themselves to it (Telegram, WhatsApp). False if there is no window.
bool showShareSheet(const QStringList &files);

// The accent color picked in System Settings > Appearance (the system's
// blue where there is no desktop to ask).
QColor accentColor();
// Calls `changed` on the main thread whenever the user picks another one.
void onAccentChanged(const std::function<void()> &changed);

// For tests/playcheck: the menu bar as the system has it, one entry for
// each menu, "Title: Item | Item | ..." ("-" for a separator, "Item >" for
// a submenu, the key in brackets where an item has one), and `item` of
// `menu` picked as with the mouse (false if there is none; an empty `menu`
// is the one named after the app).
QStringList menuBar();
bool chooseMenuItem(const QString &menu, const QString &item);

// For tests/playcheck: the app the user is working in right now, by bundle
// identifier ("com.apple.finder"), and the classes of this app's windows
// that are on the screen.
QString frontmostApp();
QStringList windowClasses();

} // namespace MacDesktop
