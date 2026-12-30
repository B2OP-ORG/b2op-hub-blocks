#pragma once

#include "ProjectUi.h"
#include "blocks/BlockCanvas.h"
#include "blocks/Codegen.h"
#include "editor/TextSearch.h"
#include "lsp/Text.h"
#include "ui/EditorHost.h"
#include "ui/Textures.h"

#include <imgui.h>

#include <memory>
#include <cstdint>
#include <optional>
#include <string>

namespace b2op::ui
{

class BlockCanvas;
class CodeEditor;
class EditorAssist;
class ImageEditor;
class RemoteEditor;
class SceneEditor;
class SceneView;

/// A file of an open project in an editor tab: Python in the code editor, or an image. Blocks
/// files show their blocks, edited and written with their Python after each finished edit, or
/// that Python read-only, also beside the blocks; scene files the scene as the hub draws it, or
/// its Python, read-only, until the scene editor exists.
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
    void hidden() override;
    bool hasTabMenu() const override;
    void drawTabMenu() override;
    std::shared_ptr<undo::Scope> undoScope() override;
    bool help() override;

    int project() const { return m_project; }
    const std::string& path() const { return m_path; }
    void setPath(std::string path) { m_path = std::move(path); }

    /// Selects a place (in the shown text) the next time it is drawn.
    void reveal(lsp::Range range) { m_reveal = range; }
    CodeEditor* editor() const { return m_editor.get(); }
    /// The blocks of a blocks file, once shown.
    BlockCanvas* blockCanvas() const { return m_blocks.get(); }
    /// Shows the Python beside the blocks of a blocks file.
    void showPythonBeside(bool beside) { m_pythonBeside = beside; }
    /// The scene of a read-only scene file, once shown.
    SceneView* sceneView() const { return m_scene.get(); }
    /// The crop editor of an image file, once shown.
    ImageEditor* imageEditor() const { return m_imageEditor.get(); }
    /// The editor of a scene file, once shown.
    SceneEditor* sceneEditor() const { return m_sceneEditor.get(); }
    /// The editor of a remote controller layout, once shown.
    RemoteEditor* remoteEditor() const { return m_remoteEditor.get(); }
    /// Shows the Python of a scene file instead of the scene.
    void showScenePython(bool python) { m_scenePython = python; }
    /// Why the last change of the blocks gave no Python, or empty.
    const std::string& codegenError() const { return m_codegenError; }

  private:
    void drawText(const project::OpenProject& open, const project::ProjectFile& file);
    void drawBlocks(const project::OpenProject& open, const project::ProjectFile& file, std::string_view workspaceJson);
    /// After a finished edit, a load or a change of scenes / remote names: the file gets the
    /// blocks with their Python (the last good content stays when no Python can be made).
    void writeBlocks(const project::OpenProject& open, const project::ProjectFile& file);
    /// Marks the Python lines of the selected block.
    void markBlockLines();
    /// The file's board, the project's hubs and the settings, for the block canvas.
    BlockCanvas::Environment blockEnvironment(const project::OpenProject& open) const;
    void drawScene(const project::OpenProject& open, const project::ProjectFile& file);
    void drawImage(const project::ProjectFile& file);
    void drawRemote(const project::OpenProject& open, const project::ProjectFile& file);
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
    /// What the file was last written from: revision of the blocks, load, generator context.
    std::uint64_t m_writtenRevision = ~std::uint64_t{0};
    unsigned m_writtenLoads = 0;
    std::optional<blocks::CodegenContext> m_writtenContext;
    std::string m_codegenError;
    /// Statement blocks and their Python lines, from the last generation.
    std::vector<blocks::BlockLines> m_blockLines;
    std::string m_markedBlock = "\n";
    /// The Python shows beside the blocks, which take this share of the width.
    bool m_pythonBeside = false;
    float m_besideShare = 0.62f;
    /// drawText() draws into the side of the blocks: no note above it.
    bool m_besideBlocks = false;
    /// The mode the editor's text was taken in, and the switches of the file until then: after
    /// a switch the editor takes its text anew, which is no step of its own.
    std::optional<project::FileMode> m_textMode;
    unsigned m_textSwitches = 0;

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

    // Scene files
    std::unique_ptr<SceneView> m_scene;
    std::unique_ptr<SceneEditor> m_sceneEditor;
    bool m_scenePython = false;
    /// The images the scene shows, from the project revision they were looked at.
    unsigned m_sceneImagesRevision = ~0u;
    std::string m_sceneImagesKey;

    // Remote controller layouts
    std::unique_ptr<RemoteEditor> m_remoteEditor;

    std::unique_ptr<Texture> m_image;
    std::unique_ptr<ImageEditor> m_imageEditor;
    std::string m_imageError;
    std::string m_imageHash;
    float m_zoom = 0; // 0: fit
};

} // namespace b2op::ui
