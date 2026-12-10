#pragma once

#include "ui/Commands.h"

#include <string>
#include <string_view>

namespace b2op::ui
{

/// List of all commands with a search, operated with the keyboard.
class CommandPalette
{
  public:
    explicit CommandPalette(const Commands& commands) : m_commands(commands) {}
    void open();
    bool isOpen() const { return m_open; }
    /// Once per frame, outside of all windows.
    void draw();

  private:
    const Commands& m_commands;
    bool m_open = false;
    bool m_opening = false;
    std::string m_query;
    int m_selected = 0;
};

/// How well a title matches a search; 0 is not at all. Letters must appear in order, and the
/// beginnings of words and neighbouring letters count more. Case and accents do not matter.
int matchScore(std::string_view query, std::string_view title);
/// Whether the part occurs in the text, with the same tolerance.
bool containsText(std::string_view text, std::string_view part);

} // namespace b2op::ui
