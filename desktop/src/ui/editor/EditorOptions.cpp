#include "EditorOptions.h"

#include "settings/Schema.h"
#include "settings/Settings.h"

#include <string>

namespace b2op::ui
{

CodeEditor::Options editorOptions(const settings::Settings& s, bool readOnly)
{
    using namespace settings;
    CodeEditor::Options o;
    o.fontSize = static_cast<float>(s.get(kFontSize));
    o.lineHeight = static_cast<float>(s.get(kLineHeight));
    o.tabSize = s.getInt(kTabSize);
    o.insertSpaces = s.get(kInsertSpaces);
    o.detectIndentation = s.get(kDetectIndentation);
    o.wordWrap = s.get(kWordWrap) != "off";
    o.lineNumbers = s.get(kLineNumbers) != "off";
    o.relativeLineNumbers = s.get(kLineNumbers) == "relative";
    o.minimap = s.get(kMinimap);
    o.whitespace = s.get(kRenderWhitespace) == "all";
    o.lineHighlight = s.get(kLineHighlight) != "none";
    o.bracketColours = s.get(kBracketColours);
    o.indentGuides = s.get(kIndentGuides);
    o.closePairs = s.get(kAutoCloseBrackets) != "never" || s.get(kAutoCloseQuotes) != "never";
    o.folding = s.get(kFolding);
    o.smoothScrolling = s.get(kSmoothScrolling);
    o.cursorStyle = std::string(s.get(kCursorStyle));
    o.cursorBlinks = s.get(kCursorBlinking) != "solid";
    o.quickSuggestions = s.get(kQuickSuggestions);
    o.acceptOnEnter = s.get(kAcceptOnEnter) != "off";
    o.readOnly = readOnly;
    return o;
}

} // namespace b2op::ui
