#include "ui/Commands.h"

#include "base/Log.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"

#include <imgui_internal.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace b2op::ui
{

std::function<std::string()> text(std::string_view key)
{
    return [key = std::string(key)] { return i18n::tr(key); };
}

void Commands::add(Command command)
{
    if (find(command.id))
        throw std::logic_error("two commands are called " + command.id);
    m_commands.push_back(std::move(command));
}

const Command* Commands::find(std::string_view id) const
{
    const auto found = std::ranges::find(m_commands, id, &Command::id);
    return found == m_commands.end() ? nullptr : &*found;
}

bool Commands::run(std::string_view id) const
{
    const Command* command = find(id);
    if (!command || !command->isEnabled())
        return false;
    command->run();
    return true;
}

std::vector<Shortcut> Commands::shortcuts(const Command& command) const
{
    const auto changed = m_changed.find(command.id);
    if (changed == m_changed.end())
        return command.shortcuts;
    return changed->second ? std::vector{changed->second} : std::vector<Shortcut>{};
}

Shortcut Commands::shortcut(const Command& command) const
{
    const std::vector<Shortcut> all = shortcuts(command);
    return all.empty() ? 0 : all.front();
}

const Command* Commands::shortcutOwner(Shortcut shortcut, const Command& except) const
{
    for (const Command& command : m_commands)
    {
        const std::vector<Shortcut> used = shortcuts(command);
        if (command.id != except.id && std::ranges::find(used, shortcut) != used.end())
            return &command;
    }
    return nullptr;
}

void Commands::loadShortcuts(const settings::Settings& settings)
{
    m_changed.clear();
    for (const auto& [id, text] : settings.shortcuts())
    {
        const std::optional<Shortcut> shortcut = parseShortcut(text);
        if (shortcut && (*shortcut == 0 || isUsableShortcut(*shortcut)))
            m_changed[id] = *shortcut;
        else
            base::log::warning("Ignored shortcut \"{}\" of {}", text, id);
    }
}

void Commands::handleShortcuts() const
{
    if (ImGui::GetTopMostPopupModal())
        return; // a dialog waits for an answer
    for (const Command& command : m_commands)
    {
        for (const Shortcut shortcut : shortcuts(command))
        {
            if (!ImGui::Shortcut(shortcut, ImGuiInputFlags_RouteGlobal | (command.repeats ? ImGuiInputFlags_Repeat : ImGuiInputFlags_None)))
                continue;
            // May add commands or change shortcuts.
            if (command.isEnabled())
                command.run();
            return;
        }
    }
}

void Commands::menuItem(std::string_view id) const
{
    const Command* command = find(id);
    if (!command)
        throw std::logic_error("no command " + std::string(id));
    const std::string title = command->title();
    const std::string keys = toString(shortcut(*command));
    const bool checked = command->checked && command->checked();
    const std::string label = (checked         ? std::string(icons::kCheck)
                               : command->icon ? std::string(command->icon)
                                               : std::string("    ")) +
                              "  " + title + "###" + command->id;
    if (ImGui::MenuItem(label.c_str(), keys.c_str(), false, command->isEnabled()))
        command->run();
}

} // namespace b2op::ui
