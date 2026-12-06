#pragma once

class MainWindow;
class PlayerMenu;
class QMenuBar;

// The Mac's menu bar, at the top of the screen. It is the player's own menu
// (PlayerMenu, which stays what a right click opens) laid out the Mac way:
// what leads that menu becomes File, its submenus follow, About, Settings
// and Quit go to the menu named after the app, and Window starts with
// Minimize and Zoom. Compiled on macOS only.
namespace MacMenuBar {

// Makes the menu bar, for the whole app: a dialog in front keeps it. It
// goes when `menu` does.
QMenuBar *install(PlayerMenu *menu, MainWindow *window);

} // namespace MacMenuBar
