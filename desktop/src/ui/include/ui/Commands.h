#pragma once

#include "settings/Settings.h"
#include "ui/Shortcut.h"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::ui
{

/// Something the user can do. Menus, toolbars, shortcuts and the command palette all show and
/// run the same commands.
struct Command
{
    /// Stable, for the settings file: "view.zoomIn".
    std::string id;
    /// Translated title; asked for every time, because the language may change.
    std::function<std::string()> title;
    const char* icon = nullptr;
    /// The first one is shown and can be changed by the user.
    std::vector<Shortcut> shortcuts;
    std::function<void()> run;
    /// Without it the command is always possible.
    std::function<bool()> enabled;
    /// For commands that switch something on and off.
    std::function<bool()> checked;
    /// Left out of the command palette.
    bool hidden = false;
    /// Runs again and again while the shortcut is held down.
    bool repeats = false;

    bool isEnabled() const { return !enabled || enabled(); }
};

/// Title from the catalogs: `.title = text("desktop.commands.quit")`.
std::function<std::string()> text(std::string_view key);

class Commands
{
  public:
    void add(Command command);
    const std::vector<Command>& all() const { return m_commands; }
    const Command* find(std::string_view id) const;

    /// Runs the command if it is possible now. False if not.
    bool run(std::string_view id) const;

    /// The shortcuts in use: the user's, else the built-in ones.
    std::vector<Shortcut> shortcuts(const Command& command) const;
    /// The one to show, 0 for none.
    Shortcut shortcut(const Command& command) const;
    /// The other command that has this shortcut.
    const Command* shortcutOwner(Shortcut shortcut, const Command& except) const;
    /// Takes over the user's changes. Entries that are no shortcut are ignored.
    void loadShortcuts(const settings::Settings& settings);

    /// Runs the command whose shortcut is pressed in this frame. A text field with the focus
    /// keeps what it needs itself, such as Ctrl+C and letters.
    void handleShortcuts() const;

    /// Entry in the current ImGui menu.
    void menuItem(std::string_view id) const;

  private:
    std::vector<Command> m_commands;
    std::map<std::string, Shortcut, std::less<>> m_changed;
};

} // namespace b2op::ui
