#pragma once

#include <imgui.h>

#include <optional>
#include <string>
#include <string_view>

namespace b2op::ui
{

/// A key with modifiers, as ImGui combines them: ImGuiMod_Ctrl | ImGuiKey_S. 0 is none.
using Shortcut = ImGuiKeyChord;

/// "Ctrl+Shift+P", for the settings file and for the user.
std::string toString(Shortcut shortcut);
/// Nothing for text that is no shortcut. An empty text is "none", 0.
std::optional<Shortcut> parseShortcut(std::string_view text);

/// Whether a command may have this shortcut: typing must stay possible, so characters need
/// Ctrl or Alt. Function keys do not.
bool isUsableShortcut(Shortcut shortcut);

/// The shortcut being pressed in this frame, for choosing one; keys that are only modifiers
/// do not count.
std::optional<Shortcut> pressedShortcut();

} // namespace b2op::ui
