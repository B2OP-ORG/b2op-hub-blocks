#pragma once

#include "base/Result.h"
#include "python/Tokenizer.h"

#include <imgui.h>

#include <array>
#include <filesystem>
#include <map>
#include <string>

namespace b2op::ui
{

/// Colours of the code editor, from the web app's Dark+ / Light+ (generated/codeTheme.json).
struct CodeTheme
{
    ImU32 background = 0;
    ImU32 foreground = 0;
    ImU32 selection = 0;
    ImU32 lineNumber = 0;
    ImU32 activeLineNumber = 0;
    ImU32 cursor = 0;
    ImU32 lineHighlight = 0;
    ImU32 whitespace = 0;
    ImU32 bracketMatch = 0;
    std::array<ImU32, 3> brackets{};
    ImU32 bracketError = 0;
    ImU32 error = 0;
    ImU32 warning = 0;
    ImU32 info = 0;
    ImU32 findMatch = 0;
    /// The match the find bar is at.
    ImU32 findCurrent = 0;
    ImU32 widgetBackground = 0;
    ImU32 widgetBorder = 0;
    ImU32 indentGuide = 0;
    std::array<ImU32, python::kTokenCount> tokens{};
    /// By semantic token type, or "type.readonly".
    std::map<std::string, ImU32> semantic;
};

/// Reads both themes. Without the file the built-in fallback is used.
base::Result<> loadCodeThemes(const std::filesystem::path& resources);
/// For the current look (dark or light).
const CodeTheme& codeTheme();
const CodeTheme& codeTheme(bool dark);

} // namespace b2op::ui
