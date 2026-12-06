#include "MacMenuBar.h"

#include "AboutDialog.h"
#include "MainWindow.h"
#include "PlayerMenu.h"

#include <QAction>
#include <QDesktopServices>
#include <QMenu>
#include <QMenuBar>
#include <QUrl>

namespace {

// A shortcut the menu bar may hold: one with Command (Qt's Ctrl), Control or
// Option, or a function key. The menu bar acts wherever the focus is, so a
// bare key (Space, F, Return, the arrows) stays with the player's window, as
// on Linux: from the menu bar, Return in a dialog's search field would also
// be the main window's Fullscreen.
bool barMayHold(const QKeySequence &shortcut)
{
    if (shortcut.isEmpty())
        return true;
    const QKeyCombination first = shortcut[0];
    if (first.keyboardModifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier))
        return true;
    return first.key() >= Qt::Key_F1 && first.key() <= Qt::Key_F35;
}

// Where the system puts an item is said here (install() below), not left
// for it to tell from the item's name ("Setup...", "Options").
QAction::MenuRole placeOf(const QAction *action)
{
    return action->menuRole() == QAction::TextHeuristicRole ? QAction::NoRole : action->menuRole();
}

// True for About, Settings and Quit, which the system shows in the menu
// named after the app.
bool goesToAppMenu(const QAction *action)
{
    return placeOf(action) != QAction::NoRole;
}

// True if the menu bar needs a copy of `menu` instead of `menu` itself: it
// holds a bare shortcut, or an item that moves to the app's menu.
bool needsCopy(const QMenu *menu)
{
    const QList<QAction *> actions = menu->actions();
    for (const QAction *action : actions) {
        if (action->menu() ? needsCopy(action->menu()) : !barMayHold(action->shortcut()) || goesToAppMenu(action))
            return true;
    }
    return false;
}

// The same item without its shortcut: it looks and acts as `original` does.
QAction *standIn(QAction *original, QObject *parent)
{
    auto *item = new QAction(parent);
    item->setMenuRole(placeOf(original));
    const auto follow = [item, original] {
        item->setText(original->text());
        item->setIcon(original->icon());
        item->setEnabled(original->isEnabled());
        item->setVisible(original->isVisible());
        item->setCheckable(original->isCheckable());
        item->setChecked(original->isChecked());
    };
    follow();
    QObject::connect(original, &QAction::changed, item, follow);
    QObject::connect(item, &QAction::triggered, original, [original] { original->trigger(); });
    return item;
}

// Lays the player's menus out for the menu bar.
class Layout
{
public:
    // `source` as a submenu of the menu bar's: itself where it can be (it
    // fills itself in as it opens: the tracks, the downloads), a copy where
    // it must be one.
    QAction *place(QMenu *source, bool copyAnyway = false)
    {
        if (!copyAnyway && !needsCopy(source))
            return source->menuAction();
        auto *copy = new QMenu(source->title(), source);
        copy->setIcon(source->icon());
        fill(copy, source->actions());
        // What `source` ticks or fills in as it opens.
        QObject::connect(copy, &QMenu::aboutToShow, source, &QMenu::aboutToShow);
        return copy->menuAction();
    }

    void fill(QMenu *target, const QList<QAction *> &actions)
    {
        bool separatorDue = false;
        for (QAction *action : actions) {
            if (action->isSeparator()) {
                // Not first, last, or twice: the items around one may have
                // gone to the app's menu.
                separatorDue = !target->isEmpty();
                continue;
            }
            QAction *item = action;
            if (QMenu *submenu = action->menu()) {
                item = place(submenu);
            } else if (barMayHold(action->shortcut())) {
                action->setMenuRole(placeOf(action));
            } else {
                item = standIn(action, target);
            }
            if (!item->menu() && goesToAppMenu(item)) {
                m_forAppMenu.append(item);
                continue;
            }
            if (separatorDue)
                target->addSeparator();
            separatorDue = false;
            target->addAction(item);
        }
    }

    // The items the system moves to the app's menu: they only have to be
    // somewhere in the menu bar.
    QList<QAction *> forAppMenu() const { return m_forAppMenu; }

private:
    QList<QAction *> m_forAppMenu;
};

} // namespace

QMenuBar *MacMenuBar::install(PlayerMenu *menu, MainWindow *window)
{
    auto *bar = new QMenuBar(nullptr);
    QObject::connect(menu, &QObject::destroyed, bar, &QObject::deleteLater);

    // In the menu named after the app, where a Mac has them: About and Quit
    // (the player's own Exit). Settings is added there below.
    if (QAction *about = menu->aboutAction())
        about->setMenuRole(QAction::AboutRole);
    if (QAction *exit = menu->exitAction())
        exit->setMenuRole(QAction::QuitRole);

    // What leads the player's menu, down to its first separator, is File.
    QList<QAction *> leading;
    QList<QMenu *> submenus;
    bool inLead = true;
    const QList<QAction *> all = menu->actions();
    for (QAction *action : all) {
        if (inLead && action->isSeparator())
            inLead = false;
        else if (inLead)
            leading.append(action);
        else if (action->menu())
            submenus.append(action->menu());
    }

    // The player's menu ticks its items and fills in the playing file's
    // submenu as it opens: each of these does the same.
    // (Not when it is that menu's own submenu opening, after a right click.)
    const auto asThePlayersMenu = [menu](QMenu *top) {
        QObject::connect(top, &QMenu::aboutToShow, menu, [menu] {
            if (!menu->isVisible())
                Q_EMIT menu->aboutToShow();
        });
    };

    Layout layout;
    QMenu *file = bar->addMenu(QMenuBar::tr("File"));
    layout.fill(file, leading);
    asThePlayersMenu(file);

    for (QMenu *submenu : std::as_const(submenus)) {
        const bool isWindow = submenu == menu->windowMenu();
        QAction *placed = layout.place(submenu, isWindow);
        bar->addAction(placed);
        asThePlayersMenu(placed->menu());
        if (isWindow) {
            // The Mac's own, ahead of the player's. (Command-M is the mini
            // player's, as Ctrl+M is on Linux.)
            QMenu *windowMenu = placed->menu();
            QAction *first = windowMenu->actions().value(0);
            auto *minimize = new QAction(QMenuBar::tr("Minimize"), windowMenu);
            auto *zoom = new QAction(QMenuBar::tr("Zoom"), windowMenu);
            for (QAction *item : {minimize, zoom}) {
                item->setMenuRole(QAction::NoRole);
                windowMenu->insertAction(first, item);
            }
            windowMenu->insertSeparator(first);
            QObject::connect(minimize, &QAction::triggered, window, &QWidget::showMinimized);
            QObject::connect(zoom, &QAction::triggered, window, [window] { window->toggleZoom(); });
        } else if (submenu->actions().contains(menu->aboutAction())) {
            // Help: About has gone to the app's menu. The system adds its
            // search field; this keeps the menu from being empty, which
            // hides it.
            QAction *project = placed->menu()->addAction(QMenuBar::tr("Top Player on GitHub"));
            project->setMenuRole(QAction::NoRole);
            QObject::connect(project, &QAction::triggered, window,
                             [] { QDesktopServices::openUrl(QUrl(AboutDialog::projectUrl())); });
        }
    }

    // Settings is the Appearance dialog, which also keeps its place, and
    // its shortcut, in the Appearance menu. (Not in Qt's role for it: that
    // one always shows Command-, which is Audio Delay here, as Ctrl+, is on
    // Linux.)
    QList<QAction *> forAppMenu = layout.forAppMenu();
    if (QAction *appearance = menu->appearanceSettingsAction()) {
        auto *settings = new QAction(QMenuBar::tr("Settings…"), bar);
        settings->setMenuRole(QAction::ApplicationSpecificRole);
        QObject::connect(settings, &QAction::triggered, appearance, [appearance] { appearance->trigger(); });
        forAppMenu.append(settings);
    }
    file->addActions(forAppMenu);

    return bar;
}
