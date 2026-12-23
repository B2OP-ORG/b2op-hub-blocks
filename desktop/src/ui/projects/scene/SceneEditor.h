#pragma once

#include "SceneEditorState.h"
#include "SceneView.h"

#include "scene/Edit.h"
#include "scene/Model.h"

#include <imgui.h>

#include <functional>
#include <optional>
#include <set>
#include <string>

namespace b2op::project
{
class OpenProject;
struct ProjectFile;
} // namespace b2op::project

namespace b2op::ui
{

class ProjectUi;

/// The scene editor of one scene file (a port of the web app's SceneView.tsx): the stage with
/// LVGL's picture, selection, moving and resizing; the outline, the palette and the properties
/// as dockable parts. Every change writes the scene header and its Python into the file and is
/// one step of the file's undo history.
class SceneEditor
{
  public:
    SceneEditor(ProjectUi& ui, std::string documentId);
    ~SceneEditor();

    /// Undo, redo and the parts, for the document's toolbar.
    void drawToolbar(const project::OpenProject& open, const project::ProjectFile& file);
    static float toolbarWidth();
    void drawZoomControls() { m_view.drawZoomControls(); }
    /// Everything below the toolbar.
    void draw(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path);

    const SceneView& view() const { return m_view; }
    const std::optional<scene::SceneDoc>& doc() const { return m_doc; }
    const std::set<std::string>& selection() const { return m_selection; }
    void select(std::set<std::string> uids) { m_selection = std::move(uids); }
    /// The widget the editor has focus on, in the outline or on the stage.
    bool hasFocus() const { return m_focused; }

    // ── Editing, also for tests ──────────────────────────────────────────────────────────

    /// Writes `next` to the file as one undo step; `coalesce`: quick repeats are one step.
    void commit(scene::SceneDoc next, const std::optional<std::string>& coalesce = std::nullopt);
    /// Merges `patch` into every selected widget (null members are removed).
    void updateSelected(const std::function<base::Json(const scene::SceneWidget&)>& patch, const std::string& coalesce);
    void undo();
    void redo();
    bool canUndo() const;
    bool canRedo() const;
    void deleteSelected();
    void copySelected();
    void cutSelected();
    void paste();
    void duplicateSelected();
    void nudgeSelected(double dx, double dy);
    void addFromPalette(std::string_view kind);

  private:
    // SceneEditor.cpp: file, history, stage.
    void sync(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path);
    scene::SceneDoc displayDoc() const;
    int shownTab(const scene::SceneWidget& tabview) const;
    bool isLocked(const std::string& uid) const;
    bool isHiddenHere(const std::string& uid) const;
    void drawStage(const SceneView::Stage& stage);
    void handleKeys();
    void contextMenu();
    // SceneEditorParts.cpp: dock space, outline, palette.
    void drawParts(const std::string& id);
    void buildDock(unsigned dockspace, ImVec2 size);
    void readDock(unsigned dockspace);
    void drawOutline();
    void drawPalette();
    // SceneProperties.cpp
    void drawProperties();
    void drawSceneProperties();

    ProjectUi& m_ui;
    std::string m_documentId;
    SceneView m_view;

    // The file.
    int m_project = 0;
    std::string m_path;
    std::string m_module;
    std::string m_stateKey;
    bool m_readOnly = false;
    std::string m_content;
    std::optional<scene::SceneDoc> m_doc;
    std::string m_imagesKey;
    unsigned m_imagesRevision = ~0u;
    std::set<std::string> m_selection;

    // The stage.
    enum class Drag
    {
        None,
        Pending,
        Move,
        Resize,
        Band,
    };
    Drag m_drag = Drag::None;
    ImVec2 m_dragStart{};
    scene::SceneDoc m_dragFrom;
    std::optional<scene::SceneDoc> m_dragDoc;
    /// Resize: the handle, 0..7 clockwise from the top-left corner.
    int m_handle = 0;
    /// The widget the press was on, and whether it was selected before.
    std::string m_pressed;
    bool m_pressedWasSelected = false;
    /// Alignment guides in screen coordinates, while moving.
    std::vector<std::pair<ImVec2, ImVec2>> m_guides;
    bool m_stageFocused = false;
    bool m_focused = false;
    bool m_menuOpen = false;

    // Parts.
    unsigned m_dockBuilt = 0;
    std::string m_dockSignature;
    std::string m_renaming;
    std::string m_renameDraft;
    std::string m_renameError;
    bool m_focusRename = false;
    std::set<std::string> m_collapsed;
    bool m_sceneCollapsed = false;
    std::string m_outlineAnchor;
    /// Scene widgets of the palette dragged onto the stage.
    std::string m_paletteDrag;
};

} // namespace b2op::ui
