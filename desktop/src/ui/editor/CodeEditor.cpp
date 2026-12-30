#include "CodeEditor.h"

#include "CodeTheme.h"
#include "ui/Look.h"

#include <TextEditor.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <utility>

namespace b2op::ui
{

namespace
{

using Color = TextEditor::Color;
using DocPos = TextEditor::DocPos;

constexpr std::size_t kDiagnosticSquiggles = 1;
constexpr std::size_t kHighlightSquiggles = 2;
constexpr std::size_t kSearchSquiggles = 3;
constexpr std::size_t kLineMarkSquiggles = 4;

DocPos toDoc(lsp::Position p)
{
    return {p.line, p.column};
}

lsp::Position fromDoc(DocPos p)
{
    return {p.line, p.index};
}

constexpr std::array kDynamicSlots{
    Color::keyword,      Color::declaration,  Color::preprocessor, Color::qualifiedSeparator, Color::customColor1,
    Color::customColor2, Color::customColor3, Color::customColor4, Color::customColor5,       Color::customColor6,
    Color::customColor7, Color::customColor8, Color::customColor9,
};

/// Tokens the language server may colour differently: names, not keywords or strings.
bool takesSemanticColour(python::Token token)
{
    using python::Token;
    return token == Token::Identifier || token == Token::FunctionName || token == Token::ClassName ||
           token == Token::Self || token == Token::BuiltinFunction || token == Token::BuiltinType ||
           token == Token::Decorator;
}

} // namespace

struct CodeEditor::Language
{
    TextEditor::Language language;
    TextEditor::AutoCompleteConfig completion;
    TextEditor::AutoCompleteState* inCallback = nullptr;
};

class CodeEditor::EditStep final : public undo::Step
{
  public:
    EditStep(CodeEditor& editor, std::shared_ptr<void> change, std::size_t before, std::size_t after)
        : hashAfter(after), m_editor(editor), m_change(std::move(change)), m_hashBefore(before)
    {
    }
    void apply(undo::Direction direction, Finish finish) override
    {
        const bool forward = direction == undo::Direction::Forward;
        if (std::hash<std::string>()(m_editor.text()) != (forward ? m_hashBefore : hashAfter))
        {
            // The text changed behind the editor's back: the step fits nowhere any more.
            finish(undo::Outcome::Dropped);
            return;
        }
        m_editor.m_widget->ApplyUndoStep(m_change, forward);
        m_editor.m_textHash = forward ? hashAfter : m_hashBefore;
        finish(undo::Outcome::Done);
    }
    const void* owner() const override { return &m_editor; }

    std::size_t hashAfter;

  private:
    CodeEditor& m_editor;
    std::shared_ptr<void> m_change;
    std::size_t m_hashBefore;
};

CodeEditor::CodeEditor(std::shared_ptr<undo::Scope> scope) : m_scope(std::move(scope)), m_widget(std::make_unique<TextEditor>()), m_language(std::make_unique<Language>())
{
    m_tokenSlots.fill(static_cast<int>(Color::text));
    prepareLanguage();
    m_widget->SetChangeCallback([this] {
        ++m_revision;
        m_semantic.clear(); // their lines may have moved; the server sends new ones soon
        if (onChange)
            onChange();
    });
    m_widget->SetUndoSink([this](const std::shared_ptr<void>& change, bool merged) { record(change, merged); });
    m_textHash = std::hash<std::string>()(text());
    // Undo is a command of the application. Find and replace are ours (with regular expressions); the keys go to the application.
    TextEditor::KeyMappings keys = m_widget->GetKeyMappings();
    for (const ImGuiKeyChord chord : {ImGuiKeyChord(ImGuiMod_Ctrl | ImGuiKey_F), ImGuiKeyChord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_F),
                                      ImGuiKeyChord(ImGuiMod_Ctrl | ImGuiKey_G), ImGuiKeyChord(ImGuiMod_Ctrl | ImGuiKey_L),
                                      ImGuiKeyChord(ImGuiMod_Ctrl | ImGuiKey_Z), ImGuiKeyChord(ImGuiMod_Ctrl | ImGuiKey_Y),
                                      ImGuiKeyChord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)})
        keys.deleteMapping(chord);
    // As in other editors: Ctrl+Home and Ctrl+End go to the start and end of the text.
    using F = TextEditor::Function;
    keys.insertMapping(ImGuiMod_Ctrl | ImGuiKey_Home, false, F::moveToTop);
    keys.insertMapping(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Home, false, F::moveToTopAndSelect);
    keys.insertMapping(ImGuiMod_Ctrl | ImGuiKey_End, false, F::moveToBottom);
    keys.insertMapping(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_End, false, F::moveToBottomAndSelect);
    m_widget->SetKeyMappings(keys);
    m_widget->SetShowPanScrollIndicatorEnabled(false);
    m_widget->SetTextContextMenuCallback([this](TextEditor::PopupData& data) {
        if (contextMenu)
            contextMenu(fromDoc(data.pos));
    });
    setOptions({});
}

CodeEditor::~CodeEditor()
{
    m_scope->remove(this);
}

void CodeEditor::record(const std::shared_ptr<void>& change, bool merged)
{
    const std::size_t before = std::exchange(m_textHash, std::hash<std::string>()(text()));
    if (m_options.readOnly)
        return;
    if (merged)
        if (auto* last = dynamic_cast<EditStep*>(m_scope->newest()); last && last->owner() == this)
        {
            last->hashAfter = m_textHash;
            return;
        }
    m_scope->push(std::make_shared<EditStep>(*this, change, before, m_textHash));
}

void CodeEditor::prepareLanguage()
{
    TextEditor::Language& l = m_language->language;
    l.name = "Python";
    l.extensions = {".py"};
    l.singleLineComment = "#";
    l.hasSingleQuotedStrings = true;
    l.hasDoubleQuotedStrings = true;
    l.stringEscape = '\\';
    l.indentationForBlocks = true;
    l.lineColorizer = [this](std::size_t line, std::uint8_t state, const ImWchar* points, std::size_t count,
                             TextEditor::Color* colours) { return colourLine(line, state, points, count, colours); };
    m_widget->SetLanguage(&l);

    TextEditor::AutoCompleteConfig& c = m_language->completion;
    c.triggerCodePoints = m_triggers;
    c.triggerDelay = std::chrono::milliseconds(0);
    c.callback = [this](TextEditor::AutoCompleteState& state) {
        if (!onCompletion)
            return;
        state.suggestionsPromise = true;
        m_language->inCallback = &state;
        const bool trigger = state.searchTerm.empty();
        onCompletion(fromDoc(state.searchTermEnd), state.searchTerm, trigger);
        m_language->inCallback = nullptr;
    };
    c.accepted = [this](std::size_t index) {
        if (onAccepted)
            onAccepted(index);
    };
}

void CodeEditor::setPython(bool python)
{
    m_widget->SetLanguage(python ? &m_language->language : nullptr);
}

std::uint8_t CodeEditor::colourLine(std::size_t line, std::uint8_t state, const ImWchar* points, std::size_t count,
                                    void* out)
{
    auto* colours = static_cast<TextEditor::Color*>(out);
    std::u32string text(count, U'\0');
    for (std::size_t i = 0; i < count; ++i)
        text[i] = static_cast<char32_t>(points[i]);
    std::vector<python::Token> tokens(count);
    const python::LineState end = python::tokenizeLine(text, state, tokens);
    for (std::size_t i = 0; i < count; ++i)
        colours[i] = static_cast<Color>(m_tokenSlots[static_cast<std::size_t>(tokens[i])]);
    if (const auto runs = m_semantic.find(line); runs != m_semantic.end())
    {
        for (const Run& run : runs->second)
        {
            for (std::size_t i = run.column; i < run.column + run.length && i < count; ++i)
            {
                if (takesSemanticColour(tokens[i]))
                    colours[i] = static_cast<Color>(run.slot);
            }
        }
    }
    return end;
}

void CodeEditor::setOptions(const Options& options)
{
    m_options = options;
    TextEditor& w = *m_widget;
    w.SetTabSize(static_cast<std::size_t>(tabSize()));
    w.SetInsertSpacesOnTabs(insertsSpaces());
    w.SetWordWrapEnabled(options.wordWrap);
    w.SetShowLineNumbersEnabled(options.lineNumbers);
    w.SetShowMiniMapEnabled(options.minimap);
    w.SetShowWhitespacesEnabled(options.whitespace);
    w.SetShowCurrentLineHighlightEnabled(options.lineHighlight);
    w.SetShowMatchingBrackets(options.bracketColours);
    w.SetShowCodeBlockLines(options.indentGuides);
    w.SetCompletePairedGlyphs(options.closePairs);
    w.SetLineFoldingEnabled(options.folding);
    w.SetSmoothScrollingEnabled(options.smoothScrolling);
    w.SetReadOnlyEnabled(options.readOnly);
    w.SetAutoIndentEnabled(true);
    const float spacing = options.lineHeight > 0 ? options.lineHeight / std::max(1.0f, options.fontSize) : 1.3f;
    w.SetLineSpacing(std::clamp(spacing, 1.0f, 2.0f));

    if (options.relativeLineNumbers)
    {
        w.SetCustomLineNumberRenderer([](const TextEditor::CustomLineNumber& n) {
            const std::size_t shown = n.lineNumber == n.cursorLineNumber
                                          ? n.lineNumber + 1
                                          : (n.lineNumber > n.cursorLineNumber ? n.lineNumber - n.cursorLineNumber
                                                                               : n.cursorLineNumber - n.lineNumber);
            const std::string text = std::to_string(shown);
            const float width = ImGui::CalcTextSize(text.c_str()).x;
            n.drawList->AddText({n.pos.x + n.size.x - width, n.pos.y}, n.color, text.c_str());
        });
    }
    else
        w.ClearCustomLineNumberRenderer();

    w.SetCustomCaretRenderer([this](const TextEditor::CustomCaret& c) {
        if (!c.caretVisible && m_options.cursorBlinks)
            return;
        const std::string& style = m_options.cursorStyle;
        const ImVec2 a = c.glyphPos;
        const ImVec2 size = c.glyphSize;
        const float thick = std::max(1.0f, std::round(px(style.ends_with("-thin") ? 1 : 2)));
        if (style == "block")
            c.drawList->AddRectFilled(a, {a.x + size.x, a.y + size.y}, (c.caretColor & 0x00FFFFFF) | 0x99000000);
        else if (style == "block-outline")
            c.drawList->AddRect(a, {a.x + size.x, a.y + size.y}, c.caretColor, 0.0f, thick / 2 + 0.5f);
        else if (style.starts_with("underline"))
            c.drawList->AddRectFilled({a.x, a.y + size.y - thick}, {a.x + size.x, a.y + size.y}, c.caretColor);
        else
            c.drawList->AddRectFilled(a, {a.x + thick, a.y + size.y}, c.caretColor);
    });

    TextEditor::AutoCompleteConfig& completion = m_language->completion;
    completion.triggerOnTyping = options.quickSuggestions;
    completion.acceptOnEnter = options.acceptOnEnter;
    completion.triggerCodePoints = m_triggers;
    m_widget->SetAutoCompleteConfig(&completion);
}

int CodeEditor::tabSize() const
{
    return m_options.detectIndentation && m_detectedTabSize > 0 ? m_detectedTabSize : m_options.tabSize;
}

bool CodeEditor::insertsSpaces() const
{
    return m_options.detectIndentation && m_detectedSpaces ? *m_detectedSpaces : m_options.insertSpaces;
}

void CodeEditor::setCompletionTriggers(const std::string& characters)
{
    const std::string triggers = characters.empty() ? "." : characters;
    if (triggers == m_triggers)
        return;
    m_triggers = triggers;
    setOptions(m_options);
}

void CodeEditor::detectIndentation(std::string_view text)
{
    m_detectedTabSize = 0;
    m_detectedSpaces.reset();
    int tabs = 0;
    int spaces = 0;
    std::map<int, int> steps;
    int previous = 0;
    std::size_t start = 0;
    while (start < text.size())
    {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (line.find_first_not_of(" \t\r") == std::string_view::npos)
            continue;
        if (line.front() == '\t')
        {
            ++tabs;
            continue;
        }
        const int indent = static_cast<int>(line.find_first_not_of(' '));
        if (indent > 0)
            ++spaces;
        if (indent > previous && indent - previous <= 8)
            ++steps[indent - previous];
        previous = indent;
    }
    if (tabs == 0 && spaces == 0)
        return;
    m_detectedSpaces = spaces >= tabs;
    if (*m_detectedSpaces && !steps.empty())
    {
        const auto best = std::ranges::max_element(steps, {}, &std::pair<const int, int>::second);
        if (best->first == 2 || best->first == 4 || best->first == 8)
            m_detectedTabSize = best->first;
    }
}

void CodeEditor::setText(std::string_view text, bool keepSteps)
{
    if (!keepSteps)
        m_scope->remove(this);
    if (m_options.detectIndentation)
        detectIndentation(text);
    m_semantic.clear();
    m_widget->SetText(text);
    m_textHash = std::hash<std::string>()(this->text());
    ++m_revision;
    setOptions(m_options);
}

std::string CodeEditor::text() const
{
    return m_widget->GetText();
}

void CodeEditor::updateText(std::string_view after)
{
    const std::string before = text();
    if (before == after)
        return;
    std::size_t prefix = 0;
    const std::size_t shorter = std::min(before.size(), after.size());
    while (prefix < shorter && before[prefix] == after[prefix])
        ++prefix;
    while (prefix > 0 && (static_cast<unsigned char>(before[prefix]) & 0xC0) == 0x80)
        --prefix;
    std::size_t suffix = 0;
    while (suffix < shorter - prefix && before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
        ++suffix;
    while (suffix > 0 && (static_cast<unsigned char>(before[before.size() - suffix]) & 0xC0) == 0x80)
        --suffix;
    const auto position = [&](std::size_t offset) {
        const std::string_view head = std::string_view(before).substr(0, offset);
        const std::size_t lineStart = head.rfind('\n') == std::string_view::npos ? 0 : head.rfind('\n') + 1;
        return lsp::Position{static_cast<std::size_t>(std::ranges::count(head, '\n')),
                             lsp::codePointCount(head.substr(lineStart))};
    };
    const bool readOnly = m_options.readOnly;
    if (readOnly)
        m_widget->SetReadOnlyEnabled(false);
    applyEdits({{{position(prefix), position(before.size() - suffix)},
                 std::string(after.substr(prefix, after.size() - suffix - prefix))}});
    if (readOnly)
        m_widget->SetReadOnlyEnabled(true);
}

void CodeEditor::applyEdits(std::vector<lsp::TextEdit> edits)
{
    // From the bottom up, so that earlier edits do not move the later ones.
    std::ranges::sort(edits, [](const lsp::TextEdit& a, const lsp::TextEdit& b) { return a.range.start > b.range.start; });
    TextEditor::Changes changes;
    for (const lsp::TextEdit& edit : edits)
    {
        if (edit.range.start != edit.range.end)
            changes.deleteText(toDoc(edit.range.start), toDoc(edit.range.end));
        if (!edit.newText.empty())
            changes.insertText(toDoc(edit.range.start), edit.newText);
    }
    if (changes.empty())
        return;
    const DocPos cursorAfter = changes.applyChangesToPosition(*m_widget, m_widget->GetMainCursorPosition());
    // Its own step for undo: not merged with typing around it.
    m_widget->StartTransactionAggregation();
    m_widget->ApplyChanges(changes, cursorAfter);
    m_widget->EndTransactionAggregation();
}

void CodeEditor::applyLook()
{
    const bool dark = isDark();
    if (m_applied && dark == m_dark)
        return;
    m_dark = dark;
    m_applied = m_options;
    const CodeTheme& theme = codeTheme(dark);
    TextEditor::Palette p = dark ? TextEditor::GetDarkPalette() : TextEditor::GetLightPalette();
    const auto set = [&](Color slot, ImU32 colour) { p[static_cast<std::size_t>(slot)] = colour; };
    set(Color::background, theme.background);
    set(Color::cursor, theme.cursor);
    set(Color::selection, theme.selection);
    set(Color::whitespace, theme.whitespace);
    set(Color::matchingBracketBackground, theme.bracketMatch);
    set(Color::matchingBracketActive, theme.foreground);
    set(Color::matchingBracketLevel1, theme.brackets[0]);
    set(Color::matchingBracketLevel2, theme.brackets[1]);
    set(Color::matchingBracketLevel3, theme.brackets[2]);
    set(Color::matchingBracketError, theme.bracketError);
    set(Color::lineNumber, theme.lineNumber);
    set(Color::currentLineNumber, theme.activeLineNumber);
    set(Color::currentLineHighlight, IM_COL32(0, 0, 0, 0));
    set(Color::currentLineHighlightBorder, theme.lineHighlight);

    // Colour slots: some have a meaning for the widget (strings, comments, brackets), the
    // others are handed out by colour, so that tokens of one colour share a slot.
    using python::Token;
    std::map<ImU32, Color> byColour;
    const auto reserve = [&](Token token, Color slot) {
        set(slot, theme.tokens[static_cast<std::size_t>(token)]);
        m_tokenSlots[static_cast<std::size_t>(token)] = static_cast<int>(slot);
    };
    reserve(Token::Text, Color::text);
    reserve(Token::Identifier, Color::identifier);
    reserve(Token::String, Color::string);
    reserve(Token::Number, Color::number);
    reserve(Token::Comment, Color::comment);
    reserve(Token::Bracket, Color::punctuation);
    for (const Token token : {Token::Text, Token::String, Token::Number, Token::Comment})
        byColour.emplace(theme.tokens[static_cast<std::size_t>(token)], static_cast<Color>(m_tokenSlots[static_cast<std::size_t>(token)]));
    std::size_t next = 0;
    const auto slotFor = [&](ImU32 colour) {
        if (const auto it = byColour.find(colour); it != byColour.end())
            return it->second;
        if (next >= kDynamicSlots.size())
            return Color::text;
        const Color slot = kDynamicSlots[next++];
        set(slot, colour);
        byColour.emplace(colour, slot);
        return slot;
    };
    for (std::size_t i = 0; i < python::kTokenCount; ++i)
    {
        const auto token = static_cast<Token>(i);
        if (token == Token::Identifier || token == Token::Bracket || token == Token::String || token == Token::Number ||
            token == Token::Comment || token == Token::Text)
            continue;
        m_tokenSlots[i] = static_cast<int>(slotFor(theme.tokens[i]));
    }
    m_semanticSlots.clear();
    for (const auto& [type, colour] : theme.semantic)
        m_semanticSlots[type] = static_cast<int>(slotFor(colour));
    m_widget->SetPalette(p);
    m_semantic.clear();
    m_widget->Recolorize();
}

void CodeEditor::draw(const char* id, ImVec2 size)
{
    applyLook();
    TextEditor& w = *m_widget;
    // Hover help: only when there is something to show.
    const ImVec2 mouse = ImGui::GetMousePos();
    const bool overPopup = m_hoverRect && ImRect(*m_hoverRect).Contains(mouse);
    m_hoverRect.reset();
    const auto show = [this](lsp::Position at) {
        m_widget->SetTextHoverCallback([this, at](TextEditor::PopupData&) {
            if (hoverContent)
                hoverContent(at);
            const ImGuiWindow* popup = ImGui::GetCurrentWindow();
            // With a little around it: the way from the word to it has no gap.
            const float margin = px(4);
            m_hoverRect = {popup->Pos.x - margin, popup->Pos.y - margin, popup->Pos.x + popup->Size.x + margin,
                           popup->Pos.y + popup->Size.y + margin};
        });
    };
    if (overPopup)
    {
        // The mouse is on the popup, which may have links: it stays.
    }
    else if (onHover && w.IsMousePosOverGlyph(mouse) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
    {
        const lsp::Position at = fromDoc(w.GetDocPosAtMousePos(mouse));
        if (onHover(at))
            show(at);
        else
            w.ClearTextHoverCallback();
    }
    else
        w.ClearTextHoverCallback();

    // Scaled by ImGui with the rest of the text.
    ImGui::PushFont(fonts().code, m_options.fontSize);
    w.Render(id, size);
    ImGui::PopFont();
    m_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);

    // Ctrl and a click: go to the definition instead of another cursor.
    const ImGuiIO& io = ImGui::GetIO();
    if (onControlClick && io.KeyCtrl && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && w.IsMousePosOverGlyph(mouse) &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::IsMouseDragging(ImGuiMouseButton_Left))
    {
        const DocPos at = w.GetDocPosAtMousePos(mouse);
        w.ClearCursors();
        w.SetCursor(at);
        onControlClick(fromDoc(at));
    }
}

void CodeEditor::focus()
{
    m_widget->SetFocus();
}

lsp::Position CodeEditor::cursor() const
{
    return fromDoc(m_widget->GetMainCursorPosition());
}

lsp::Range CodeEditor::selection() const
{
    const TextEditor::DocSelection s = m_widget->GetMainCursorSelection();
    return {fromDoc(s.start), fromDoc(s.end)};
}

void CodeEditor::setCursor(lsp::Position position)
{
    m_widget->SetCursor(toDoc(position));
}

void CodeEditor::select(lsp::Range range)
{
    m_widget->SelectRegion(toDoc(range.start), toDoc(range.end));
}

ImVec2 CodeEditor::screenPosition(lsp::Position position) const
{
    return m_widget->DocPos2ScreenPos(toDoc(position));
}

float CodeEditor::lineHeight() const
{
    return m_widget->GetLineHeight();
}

std::string CodeEditor::wordAt(lsp::Position position) const
{
    return m_widget->IsWord(toDoc(position)) ? m_widget->GetWord(toDoc(position)) : std::string();
}

lsp::Range CodeEditor::wordRange(lsp::Position position) const
{
    if (!m_widget->IsWord(toDoc(position)))
        return {position, position};
    return {fromDoc(m_widget->FindWordStart(toDoc(position))), fromDoc(m_widget->FindWordEnd(toDoc(position)))};
}

std::string CodeEditor::nameAt(lsp::Position position) const
{
    // Behind a word counts too, as where the cursor is after typing it.
    if (!m_widget->IsWord(toDoc(position)) && position.column > 0)
        --position.column;
    const lsp::Range word = wordRange(position);
    if (word.start == word.end)
        return {};
    const std::u32string text = python::toCodePoints(line(position.line));
    std::size_t begin = std::min(word.start.column, text.size());
    const auto inName = [](char32_t c) { return c == U'_' || (c >= U'0' && c <= U'9') || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c >= 0x80; };
    while (begin > 1 && text[begin - 1] == U'.' && inName(text[begin - 2]))
    {
        --begin;
        while (begin > 0 && inName(text[begin - 1]))
            --begin;
    }
    std::string name;
    for (std::size_t i = begin; i < word.start.column && i < text.size(); ++i)
        name += text[i] < 0x80 ? static_cast<char>(text[i]) : '?';
    return name + wordAt(position);
}

std::string CodeEditor::line(std::size_t index) const
{
    return m_widget->GetLineText(index);
}

std::size_t CodeEditor::lineCount() const
{
    return m_widget->GetLineCount();
}

void CodeEditor::setDiagnostics(const std::vector<lsp::Diagnostic>& diagnostics)
{
    TextEditor& w = *m_widget;
    w.ClearSquiggles(kDiagnosticSquiggles);
    const CodeTheme& theme = codeTheme();
    // Less severe first: a glyph has one squiggle, the last one wins.
    std::vector<const lsp::Diagnostic*> sorted;
    for (const lsp::Diagnostic& d : diagnostics)
    {
        if (d.severity != lsp::Severity::Hint)
            sorted.push_back(&d);
    }
    std::ranges::stable_sort(sorted, [](const lsp::Diagnostic* a, const lsp::Diagnostic* b) {
        return static_cast<int>(a->severity) > static_cast<int>(b->severity);
    });
    for (const lsp::Diagnostic* d : sorted)
    {
        lsp::Range range = d->range;
        if (range.start == range.end)
        {
            // At least the word there, or one character.
            range = wordRange(range.start);
            if (range.start == range.end)
            {
                if (range.start.column > 0 && range.start.column >= line(range.start.line).size())
                    --range.start.column;
                else
                    ++range.end.column;
            }
        }
        const ImU32 colour = d->severity == lsp::Severity::Error     ? theme.error
                             : d->severity == lsp::Severity::Warning ? theme.warning
                                                                     : theme.info;
        w.AddSquiggle(toDoc(range.start), toDoc(range.end), kDiagnosticSquiggles, colour, d->message);
    }
}

void CodeEditor::setSemanticTokens(const std::vector<lsp::SemanticToken>& tokens, const lsp::SemanticLegend& legend)
{
    applyLook();
    m_semantic.clear();
    const auto readonly = std::ranges::find(legend.modifiers, "readonly");
    const std::uint32_t readonlyBit =
        readonly == legend.modifiers.end() ? 0 : 1u << static_cast<std::uint32_t>(readonly - legend.modifiers.begin());
    for (const lsp::SemanticToken& t : tokens)
    {
        if (t.type >= legend.types.size())
            continue;
        const std::string& type = legend.types[t.type];
        auto slot = m_semanticSlots.end();
        if (t.modifiers & readonlyBit)
            slot = m_semanticSlots.find(type + ".readonly");
        if (slot == m_semanticSlots.end())
            slot = m_semanticSlots.find(type);
        if (slot != m_semanticSlots.end())
            m_semantic[t.line].push_back({t.column, t.length, slot->second});
    }
    m_widget->Recolorize();
}

void CodeEditor::setHighlights(const std::vector<lsp::Range>& ranges, std::optional<std::size_t> current)
{
    m_widget->ClearSquiggles(kHighlightSquiggles);
    for (std::size_t i = 0; i < ranges.size(); ++i)
        m_widget->AddSquiggle(toDoc(ranges[i].start), toDoc(ranges[i].end), kHighlightSquiggles,
                              i == current ? codeTheme().findCurrent : codeTheme().findMatch, {},
                              TextEditor::SquiggleStyle::background);
}

void CodeEditor::setLineMark(std::optional<std::pair<std::size_t, std::size_t>> lines)
{
    m_widget->ClearSquiggles(kLineMarkSquiggles);
    if (!lines)
        return;
    const lsp::Position start{lines->first, 0};
    const lsp::Position end{lines->second, std::size_t{1} << 30}; // the end of the line
    m_widget->AddSquiggle(toDoc(start), toDoc(end), kLineMarkSquiggles, codeTheme().selection, {}, TextEditor::SquiggleStyle::background);
    m_widget->ScrollToLine(lines->first);
}

void CodeEditor::setSearchHighlights(const std::vector<lsp::Range>& ranges)
{
    m_widget->ClearSquiggles(kSearchSquiggles);
    for (const lsp::Range& r : ranges)
        m_widget->AddSquiggle(toDoc(r.start), toDoc(r.end), kSearchSquiggles, codeTheme().findMatch, {},
                              TextEditor::SquiggleStyle::background);
}

void CodeEditor::setSuggestions(const std::vector<Suggestion>& suggestions)
{
    m_suggestions = suggestions;
    std::vector<std::string> texts;
    std::vector<std::string> labels;
    for (const Suggestion& s : suggestions)
    {
        texts.push_back(s.text);
        labels.push_back(s.label.empty() ? s.text : s.label);
    }
    if (TextEditor::AutoCompleteState* state = m_language->inCallback)
    {
        state->suggestions = std::move(texts);
        state->labels = std::move(labels);
        return;
    }
    m_widget->SetAutoCompleteSuggestions(texts, labels);
}

std::optional<CodeEditor::SuggestionView> CodeEditor::suggestionView() const
{
    if (!m_widget->IsAutoCompleteActive() || m_suggestions.empty())
        return std::nullopt;
    return SuggestionView{m_widget->GetAutoCompleteSelection(), m_widget->GetAutoCompletePopupPos(),
                          m_widget->GetAutoCompletePopupSize()};
}

void CodeEditor::closeSuggestions()
{
    m_widget->CancelAutoComplete();
}

} // namespace b2op::ui
