#pragma once

#include "HoverPopup.h"
#include "lsp/Protocol.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace b2op::ui
{

class CodeEditor;
class LanguageUi;

/// What the language server adds to one code editor: completion, hover help, parameter hints,
/// error marks, colours, navigation and rename.
class EditorAssist
{
  public:
    EditorAssist(LanguageUi& ui, CodeEditor& editor);
    ~EditorAssist();
    EditorAssist(const EditorAssist&) = delete;
    EditorAssist& operator=(const EditorAssist&) = delete;

    /// The file on disk, and the text the server gets for the editor's text (with a hidden
    /// header, Windows line breaks): called before asking the server, so it knows the newest
    /// text.
    void setFile(std::filesystem::path file, std::function<std::string()> serverText);
    /// The editor shows the file from this line on (blocks and scene files).
    void setHiddenLines(std::size_t lines) { m_hidden = lines; }
    /// Parameter hints on or off.
    void setParameterHints(bool on) { m_parameterHints = on; }

    /// Around the editor's draw().
    void beforeDraw();
    void afterDraw();

    void goToDefinition();
    /// The documentation about the name at the cursor.
    void showHelp();
    void findReferences();
    void startRename();
    void triggerParameterHints();

  private:
    lsp::Position toServer(lsp::Position p) const { return {p.line + m_hidden, p.column}; }
    lsp::Range toEditor(lsp::Range r) const;
    bool ready() const;
    void pushText();
    void complete(lsp::Position at, const std::string& word, bool trigger);
    void showCompletion();
    void accepted(std::size_t index);
    void updateHover();
    void askHelp(lsp::Position at);
    void requestSignature();
    void drawSignature();
    void drawCompletionDetails();
    void drawRename();
    void updateMarks();

    LanguageUi& m_ui;
    CodeEditor& m_editor;
    std::filesystem::path m_file;
    std::function<std::string()> m_serverText;
    std::size_t m_hidden = 0;
    bool m_parameterHints = true;

    // Completion
    int m_completionRequest = 0;
    std::optional<lsp::CompletionList> m_list;
    lsp::Position m_listStart;
    std::string m_word;
    std::vector<std::size_t> m_shown;
    std::optional<std::size_t> m_resolving;

    // Hover
    lsp::Range m_hoverWord;
    std::chrono::steady_clock::time_point m_hoverSince;
    int m_hoverRequest = 0;
    bool m_hoverAsked = false;
    std::optional<lsp::Hover> m_hover;
    /// Page id of the documentation about it, or empty.
    std::string m_hoverPage;
    int m_hoverPlaceRequest = 0;
    HoverPopup m_popup;
    unsigned m_hoverRevision = 0;
    /// Where the mouse was at the last change of the text.
    std::optional<ImVec2> m_restingMouse;

    // Parameter hints
    int m_signatureRequest = 0;
    std::optional<lsp::SignatureHelp> m_signature;
    std::size_t m_signatureLine = 0;
    /// In the last frame.
    ImVec2 m_signatureSize;
    float m_detailsHeight = 0;
    unsigned m_seenRevision = 0;

    // Marks
    unsigned m_diagnosticsRevision = ~0u;
    int m_tokensVersion = -1;
    int m_tokensRequest = 0;
    std::chrono::steady_clock::time_point m_tokensDue;

    // Rename
    bool m_renameOpen = false;
    bool m_renameFocus = false;
    std::string m_renameText;
    lsp::Position m_renameAt;
};

} // namespace b2op::ui
