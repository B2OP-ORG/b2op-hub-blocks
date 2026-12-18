#pragma once

#include "ProjectUi.h"
#include "blocks/BlockCanvas.h"
#include "editor/TextSearch.h"
#include "lsp/Text.h"
#include "ui/EditorHost.h"
#include "ui/Textures.h"

#include <imgui.h>

#include <memory>
#include <optional>
#include <string>

namespace b2op::ui
{

class BlockCanvas;
class CodeEditor;
class EditorAssist;

/// A file of an open project in an editor tab: Python in the code editor, or an image. Blocks
/// files show their blocks (a preview that cannot change them yet) or their Python, read-only;
/// scene files their Python, read-only, until the scene editor exists.
class FileDocument final : public Document
{
  public:
    FileDocument(ProjectUi& ui, std::string id, int project, std::string path);
    ~FileDocument() override;

    std::string id() const override { return m_id; }
    std::string title() const override;
    const char* icon() const override;
    /// Not on disk yet; it saves itself soon.
    bool isModified() const override;
    bool asksBeforeClosing() const override { return false; }
    void draw() override;

    int project() const { return m_project; }
    const std::string& path() const { return m_path; }
    void setPath(std::string path) { m_path = std::move(path); }

    /// Selects a place (in the shown text) the next time it is drawn.
    void reveal(lsp::Range range) { m_reveal = range; }
    CodeEditor* editor() const { return m_editor.get(); }

  private:
    void drawText(const project::OpenProject& open, const project::ProjectFile& file);
    void drawBlocks(const project::OpenProject& open, const project::ProjectFile& file, std::string_view workspaceJson);
    /// The file's board, the project's hubs and the settings, for the block canvas.
    BlockCanvas::Environment blockEnvironment(const project::OpenProject& open) const;
    void drawImage(const project::ProjectFile& file);
    void drawFindBar();
    void drawStatus();
    void handleKeys();
    void closeFind();
    void updateMatches();
    void showMatches();
    /// The match that is selected in the editor.
    std::optional<std::size_t> currentMatch() const;
    void selectMatch(int step);
    /// The first match at or after `at` for step 0 and 1, the one before for -1; around the end.
    void selectMatchFrom(lsp::Position at, int step);
    void replaceOne();
    void replaceAll();
    std::filesystem::path diskPath() const;
    std::string serverText() const;

    ProjectUi& m_ui;
    std::string m_id;
    int m_project;
    std::string m_path;

    std::unique_ptr<CodeEditor> m_editor;
    std::unique_ptr<EditorAssist> m_assist;
    /// The text the editor last got from the project or gave to it ("\n" line breaks).
    std::string m_synced;
    /// What comes before the shown text in the file: a blocks or scene header.
    std::string m_prefix;
    bool m_crlf = false;
    unsigned m_revision = 0;
    // Blocks files
    bool m_showPython = false;
    std::unique_ptr<BlockCanvas> m_blocks;
    std::string m_shownPath;
    unsigned m_pushedRevision = 0;
    std::optional<lsp::Range> m_reveal;

    // Find and replace in the file.
    bool m_findOpen = false;
    bool m_replaceOpen = false;
    bool m_findFocus = false;
    SearchQuery m_query;
    std::string m_replacement;
    std::vector<SearchMatch> m_matches;
    std::string m_findError;
    /// The match the highlights show as the current one.
    std::optional<std::size_t> m_shownCurrent;
    unsigned m_matchesRevision = ~0u;
    SearchQuery m_matchesQuery;
    std::string m_matchesReplacement;
    /// Where find as you type starts.
    lsp::Position m_findAnchor;
    bool m_findBarFocused = false;

    std::unique_ptr<Texture> m_image;
    std::string m_imageError;
    std::string m_imageHash;
    float m_zoom = 0; // 0: fit
};

} // namespace b2op::ui
