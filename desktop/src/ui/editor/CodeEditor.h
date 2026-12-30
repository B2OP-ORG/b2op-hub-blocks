#pragma once

#include "lsp/Protocol.h"
#include "lsp/Text.h"
#include "python/Tokenizer.h"
#include "undo/Store.h"

#include <imgui.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class TextEditor;

namespace b2op::ui
{

/// A Python code editor: our own wrapper around ImGuiColorTextEdit, so that the rest of the
/// program never uses the library and it could be replaced. Positions are lsp::Position: line
/// and column in code points. The editor owns its text; each change is a
/// step of an undo scope.
class CodeEditor
{
  public:
    /// From the code editor settings; values the widget cannot do are mapped to the nearest.
    struct Options
    {
        float fontSize = 15;
        /// 0: automatic.
        float lineHeight = 0;
        int tabSize = 4;
        bool insertSpaces = true;
        /// Tab size and spaces or tabs from the file's own indentation.
        bool detectIndentation = true;
        bool wordWrap = false;
        bool lineNumbers = true;
        bool relativeLineNumbers = false;
        bool minimap = false;
        bool whitespace = false;
        bool lineHighlight = true;
        bool bracketColours = true;
        bool indentGuides = true;
        bool closePairs = true;
        bool folding = true;
        bool smoothScrolling = false;
        /// "line", "line-thin", "block", "block-outline", "underline", "underline-thin"
        std::string cursorStyle = "line";
        bool cursorBlinks = true;
        bool quickSuggestions = true;
        bool acceptOnEnter = true;
        bool readOnly = false;
        bool operator==(const Options&) const = default;
    };

    /// Its changes are steps of `scope`, which may hold others of the same file. They go when the
    /// editor does. While it is read-only, changes are not recorded.
    explicit CodeEditor(std::shared_ptr<undo::Scope> scope = undo::Scope::create());
    ~CodeEditor();
    CodeEditor(const CodeEditor&) = delete;
    CodeEditor& operator=(const CodeEditor&) = delete;

    void setOptions(const Options& options);
    /// Python colours, comment toggling and folding by indentation; otherwise plain text.
    void setPython(bool python);
    const Options& options() const { return m_options; }
    /// Tab size and spaces in use (after detection).
    int tabSize() const;
    bool insertsSpaces() const;

    /// New text; the cursor goes to the top. Undo starts again, unless `keepSteps`: for a text
    /// that another step of the scope brought back, which the steps before it fit.
    void setText(std::string_view text, bool keepSteps = false);
    /// Text changed elsewhere (on disk, by a rename in another file): replaced as one change
    /// that can be undone; the cursor stays where it can.
    void updateText(std::string_view text);
    std::string text() const;
    /// Counts changes of the text, also by undo.
    unsigned revision() const { return m_revision; }

    /// Draws it in the rest of the window.
    void draw(const char* id, ImVec2 size = {0, 0});
    bool isFocused() const { return m_focused; }
    void focus();

    // ── Cursor and selection ─────────────────────────────────────────────────────────────

    lsp::Position cursor() const;
    lsp::Range selection() const;
    void setCursor(lsp::Position position);
    void select(lsp::Range range);
    /// Screen position of a place, after draw(); top left of its glyph.
    ImVec2 screenPosition(lsp::Position position) const;
    float lineHeight() const;
    /// The word at a place, or empty.
    std::string wordAt(lsp::Position position) const;
    lsp::Range wordRange(lsp::Position position) const;
    /// The name with what is in front of its dots: "hub.lcd.on" at "on", "hub.lcd" at "lcd".
    std::string nameAt(lsp::Position position) const;
    std::string line(std::size_t index) const;
    std::size_t lineCount() const;

    // ── Edits ────────────────────────────────────────────────────────────────────────────

    /// Several edits as one change that can be undone; positions refer to the text before.
    void applyEdits(std::vector<lsp::TextEdit> edits);
    void undo() { m_scope->undo(); }
    void redo() { m_scope->redo(); }
    bool canUndo() const { return m_scope->canUndo(); }
    bool canRedo() const { return m_scope->canRedo(); }

    // ── Marks ────────────────────────────────────────────────────────────────────────────

    void setDiagnostics(const std::vector<lsp::Diagnostic>& diagnostics);
    /// Colours from the language server on top of the tokenizer's, until the next change.
    void setSemanticTokens(const std::vector<lsp::SemanticToken>& tokens, const lsp::SemanticLegend& legend);
    /// Backgrounds behind the matches of the find bar; `current` is the one it is at.
    void setHighlights(const std::vector<lsp::Range>& ranges, std::optional<std::size_t> current = std::nullopt);
    /// Backgrounds behind the matches of the search panel.
    void setSearchHighlights(const std::vector<lsp::Range>& ranges);
    /// A background behind whole lines (first, last; 0-based), shown when drawn next; nothing
    /// clears it.
    void setLineMark(std::optional<std::pair<std::size_t, std::size_t>> lines);

    // ── Help from a language server ──────────────────────────────────────────────────────

    struct Suggestion
    {
        std::string text;  ///< inserted
        std::string label; ///< shown
    };
    /// Asked when completion starts or the word grows: give suggestions with
    /// setSuggestions(), now or later. `word` is what was typed of the name so far.
    std::function<void(lsp::Position at, const std::string& word, bool typedTrigger)> onCompletion;
    /// A suggestion was inserted.
    std::function<void(std::size_t index)> onAccepted;
    void setSuggestions(const std::vector<Suggestion>& suggestions);
    /// Index of the selected suggestion and where the list is on the screen; nothing when closed.
    struct SuggestionView
    {
        std::size_t index = 0;
        ImVec2 position;
        ImVec2 size;
    };
    std::optional<SuggestionView> suggestionView() const;
    void closeSuggestions();
    /// Characters that start completion, besides letters.
    void setCompletionTriggers(const std::string& characters);

    /// The mouse rests on text: return true when there is something to show, and draw it in
    /// hoverContent. Called every frame while the mouse is over a glyph.
    std::function<bool(lsp::Position at)> onHover;
    std::function<void(lsp::Position at)> hoverContent;
    /// Ctrl and a click.
    std::function<void(lsp::Position at)> onControlClick;
    /// Right click: entries for the context menu, drawn inside it.
    std::function<void(lsp::Position at)> contextMenu;
    /// After each change of the text, with the change's ranges in the text before.
    std::function<void()> onChange;

  private:
    class EditStep;
    /// The widget made a change, or added typing to the last one.
    void record(const std::shared_ptr<void>& change, bool merged);

    void applyLook();
    void detectIndentation(std::string_view text);
    std::uint8_t colourLine(std::size_t line, std::uint8_t state, const ImWchar* points, std::size_t count, void* colours);
    void prepareLanguage();

    std::shared_ptr<undo::Scope> m_scope;
    std::unique_ptr<TextEditor> m_widget;
    /// Of the text after the last recorded change: a step fits only the text it was made in.
    std::size_t m_textHash = 0;
    struct Language;
    std::unique_ptr<Language> m_language;
    Options m_options;
    int m_detectedTabSize = 0;
    std::optional<bool> m_detectedSpaces;
    unsigned m_revision = 0;
    bool m_focused = false;
    /// Where the hover popup was in the last frame.
    std::optional<ImVec4> m_hoverRect;
    bool m_dark = true;
    std::optional<Options> m_applied;
    std::string m_triggers = ".";
    std::vector<Suggestion> m_suggestions;
    /// Semantic colours by line: column, length, colour slot.
    struct Run
    {
        std::size_t column;
        std::size_t length;
        int slot;
    };
    std::map<std::size_t, std::vector<Run>> m_semantic;
    std::array<int, python::kTokenCount> m_tokenSlots{};
    std::map<std::string, int> m_semanticSlots;
};

} // namespace b2op::ui
