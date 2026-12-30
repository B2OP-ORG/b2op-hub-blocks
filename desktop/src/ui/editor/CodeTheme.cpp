#include "CodeTheme.h"

#include "base/Json.h"
#include "ui/Look.h"

#include <charconv>

namespace b2op::ui
{

namespace
{

/// "#rrggbbaa" → ImU32; `fallback` when broken.
ImU32 parseColour(const base::Json& value, ImU32 fallback)
{
    if (!value.is_string())
        return fallback;
    const std::string text = value.get<std::string>();
    if (text.size() != 9 || text[0] != '#')
        return fallback;
    unsigned int number = 0;
    const auto [ptr, ec] = std::from_chars(text.data() + 1, text.data() + 9, number, 16);
    if (ec != std::errc())
        return fallback;
    return IM_COL32((number >> 24) & 0xFF, (number >> 16) & 0xFF, (number >> 8) & 0xFF, number & 0xFF);
}

CodeTheme fallbackTheme(bool dark)
{
    CodeTheme t;
    t.background = dark ? IM_COL32(30, 30, 30, 255) : IM_COL32(255, 255, 255, 255);
    t.foreground = dark ? IM_COL32(212, 212, 212, 255) : IM_COL32(0, 0, 0, 255);
    t.selection = dark ? IM_COL32(38, 79, 120, 255) : IM_COL32(173, 214, 255, 255);
    t.lineNumber = dark ? IM_COL32(133, 133, 133, 255) : IM_COL32(35, 120, 147, 255);
    t.activeLineNumber = dark ? IM_COL32(198, 198, 198, 255) : IM_COL32(11, 33, 111, 255);
    t.cursor = t.foreground;
    t.lineHighlight = dark ? IM_COL32(40, 40, 40, 255) : IM_COL32(238, 238, 238, 255);
    t.whitespace = dark ? IM_COL32(227, 228, 226, 41) : IM_COL32(51, 51, 51, 51);
    t.bracketMatch = IM_COL32(0, 100, 0, 26);
    t.brackets = {t.foreground, t.foreground, t.foreground};
    t.bracketError = IM_COL32(255, 18, 18, 204);
    t.error = dark ? IM_COL32(241, 76, 76, 255) : IM_COL32(229, 20, 0, 255);
    t.warning = dark ? IM_COL32(204, 167, 0, 255) : IM_COL32(191, 136, 3, 255);
    t.info = IM_COL32(55, 148, 255, 255);
    t.findMatch = IM_COL32(234, 92, 0, 85);
    t.findCurrent = dark ? IM_COL32(81, 92, 106, 255) : IM_COL32(168, 172, 148, 255);
    t.widgetBackground = dark ? IM_COL32(37, 37, 38, 255) : IM_COL32(243, 243, 243, 255);
    t.widgetBorder = dark ? IM_COL32(69, 69, 69, 255) : IM_COL32(200, 200, 200, 255);
    t.indentGuide = dark ? IM_COL32(64, 64, 64, 255) : IM_COL32(211, 211, 211, 255);
    t.tokens.fill(t.foreground);
    return t;
}

CodeTheme parseTheme(const base::Json& json, bool dark)
{
    CodeTheme t = fallbackTheme(dark);
    const base::Json editor = json.value("editor", base::Json::object());
    const auto colour = [&](const char* key, ImU32& target) { target = parseColour(editor.value(key, base::Json()), target); };
    colour("editor.background", t.background);
    colour("editor.foreground", t.foreground);
    colour("editor.selectionBackground", t.selection);
    colour("editorLineNumber.foreground", t.lineNumber);
    colour("editorLineNumber.activeForeground", t.activeLineNumber);
    colour("editorCursor.foreground", t.cursor);
    colour("editor.lineHighlightBorder", t.lineHighlight);
    colour("editorWhitespace.foreground", t.whitespace);
    colour("editorBracketMatch.background", t.bracketMatch);
    colour("editorBracketHighlight.foreground1", t.brackets[0]);
    colour("editorBracketHighlight.foreground2", t.brackets[1]);
    colour("editorBracketHighlight.foreground3", t.brackets[2]);
    colour("editorBracketHighlight.unexpectedBracket.foreground", t.bracketError);
    colour("editorError.foreground", t.error);
    colour("editorWarning.foreground", t.warning);
    colour("editorInfo.foreground", t.info);
    colour("editor.findMatchHighlightBackground", t.findMatch);
    colour("editor.findMatchBackground", t.findCurrent);
    colour("editorWidget.background", t.widgetBackground);
    colour("editorWidget.border", t.widgetBorder);
    colour("editorIndentGuide.background1", t.indentGuide);
    const base::Json tokens = json.value("tokens", base::Json::object());
    for (std::size_t i = 0; i < python::kTokenCount; ++i)
    {
        const auto token = static_cast<python::Token>(i);
        t.tokens[i] = parseColour(tokens.value(std::string(python::tokenName(token)), base::Json()), t.foreground);
    }
    for (const auto& [type, value] : json.value("semantic", base::Json::object()).items())
        t.semantic[type] = parseColour(value, t.foreground);
    return t;
}

std::array<CodeTheme, 2>& themes()
{
    static std::array<CodeTheme, 2> all{fallbackTheme(false), fallbackTheme(true)};
    return all;
}

} // namespace

base::Result<> loadCodeThemes(const std::filesystem::path& resources)
{
    base::Result<base::Json> json = base::readJsonFile(resources / "generated" / "codeTheme.json");
    if (!json)
        return base::fail(json.error());
    themes()[0] = parseTheme(json->value("light", base::Json::object()), false);
    themes()[1] = parseTheme(json->value("dark", base::Json::object()), true);
    return {};
}

const CodeTheme& codeTheme(bool dark)
{
    return themes()[dark ? 1 : 0];
}

const CodeTheme& codeTheme()
{
    return codeTheme(isDark());
}

bool takesSemanticColour(python::Token token)
{
    using python::Token;
    return token == Token::Identifier || token == Token::FunctionName || token == Token::ClassName ||
           token == Token::Self || token == Token::BuiltinFunction || token == Token::BuiltinType ||
           token == Token::Decorator;
}

std::optional<ImU32> semanticColour(const std::string& type, bool isReadonly)
{
    const std::map<std::string, ImU32>& colours = codeTheme().semantic;
    auto found = isReadonly ? colours.find(type + ".readonly") : colours.end();
    if (found == colours.end())
        found = colours.find(type);
    return found == colours.end() ? std::nullopt : std::optional(found->second);
}

} // namespace b2op::ui
