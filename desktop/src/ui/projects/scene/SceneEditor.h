#pragma once

#include "projects/SnapshotHistory.h"

#include "PartsDock.h"
#include "SceneEditorState.h"
#include "SceneView.h"

#include "scene/Edit.h"
#include "scene/Model.h"

#include <imgui.h>

#include <functional>
#include <memory>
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
    void undo() { m_history.undo(); }
    void redo() { m_history.redo(); }
    bool canUndo() const;
    bool canRedo() const;
    void deleteSelected();
    void copySelected();
    void cutSelected();
    void paste();
    void duplicateSelected();
    void nudgeSelected(double dx, double dy);
    void addFromPalette(std::string_view kind);
    /// A picture file for an image widget: uploaded into the project as the web app does, then
    /// shown by widget `target`, or by a new image widget at `at` (the screen's middle without).
    void uploadImage(const std::string& fileName, std::string bytes, std::optional<scene::Vec> at, std::optional<std::string> target);
    /// A project image shown by widget `target`, or by a new image widget at `at`.
    void placeImage(const std::string& path, std::optional<scene::Vec> at, std::optional<std::string> target);
    /// Renames a widget; when other files use it, a dialog lists them first.
    void renameWidget(const std::string& uid, const std::string& name);
    /// The button simulation: the scene as on the hub, the hub's buttons on the keyboard.
    bool isPreview() const { return m_preview; }
    void setPreview(bool preview);
    /// What reached the program in the simulation, oldest first.
    const std::vector<std::string>& events() const { return m_events; }
    /// Picks a drawing tool (empty: none).
    void setTool(std::string tool);
    const std::string& tool() const { return m_tool; }

  private:
    /// Undo and redo: shows another content. False in the middle of a drag.
    bool restore(SnapshotHistory::Snapshot snapshot);
    enum class Drag
    {
        None,
        Pending,
        Move,
        Resize,
        Band,
        Rotate,
        Point,
        Crop,
    };
    /// What a press on the stage would take hold of.
    struct Grab
    {
        enum class Kind
        {
            None,
            Resize,
            Rotate,
            Point,
            Mid,
            Crop,
        };
        Kind kind = Kind::None;
        int index = 0;
    };
    // SceneEditor.cpp: file, history, stage.
    void sync(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path);
    scene::SceneDoc displayDoc() const;
    int shownTab(const scene::SceneWidget& tabview) const;
    bool isLocked(const std::string& uid) const;
    bool isHiddenHere(const std::string& uid) const;
    void drawStage(const SceneView::Stage& stage);
    void handleKeys();
    // SceneEditorTools.cpp: handles and drawing tools.
    Grab grabAt(const SceneView::Stage& stage, const scene::SceneDoc& doc, const scene::SceneWidget& w, ImVec2 mouse) const;
    void drawHandles(const SceneView::Stage& stage, const scene::SceneDoc& doc, const scene::SceneWidget& w);
    void dragHandle(const SceneView::Stage& stage, double dx, double dy);
    void drawTool(const SceneView::Stage& stage);
    void finishPolyline(bool closed);
    void drawAngleDial(const scene::SceneWidget& w);
    /// Image widgets whose size changed between two scenes (all of `after` without `before`)
    /// get their pictures made again at that size.
    void fitImages(const scene::SceneDoc* before, const scene::SceneDoc& after);
    void drawImageField(const scene::SceneWidget& w);
    // The simulation.
    void drawButtons();
    void previewKeys();
    void press(preview::LvglStage::Button button);
    void release();
    void contextMenu();
    // SceneEditorParts.cpp: dock space, outline, palette.
    void drawParts(const std::string& id);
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
    Drag m_drag = Drag::None;
    ImVec2 m_dragStart{};
    scene::SceneDoc m_dragFrom;
    std::optional<scene::SceneDoc> m_dragDoc;
    /// Resize: the handle, 0..7 clockwise from the top-left corner.
    int m_handle = 0;
    /// The widget the press was on, and whether it was selected before.
    std::string m_pressed;
    bool m_pressedWasSelected = false;
    /// Rotate: where the press was, from the widget's centre (LCD pixels, screen-aligned).
    scene::Vec m_pivot;
    /// Rotate: the angle shown next to the handle.
    std::optional<double> m_rotateLabel;
    /// The drawing tool in use ("line", "polyline", "pen", "rect", "ellipse", "arcline"), or empty.
    std::string m_tool;
    std::vector<scene::Point> m_drawPoints;
    std::optional<scene::Point> m_drawStart;
    bool m_penDown = false;
    bool m_preview = false;
    /// Callbacks that may come after the editor is gone check this.
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    std::vector<std::string> m_events;
    std::optional<ImGuiKey> m_heldKey;
    bool m_heldButton = false;
    /// The arc angle dial: the handle dragged (0 start, 1 end) and its angle.
    int m_dialHandle = -1;
    double m_dialAngle = 0;
    /// Alignment guides in screen coordinates, while moving.
    std::vector<std::pair<ImVec2, ImVec2>> m_guides;
    bool m_stageFocused = false;
    bool m_focused = false;
    bool m_menuOpen = false;

    // Parts.
    PartsDock m_dock;
    std::string m_renaming;
    std::string m_renameDraft;
    std::string m_renameError;
    bool m_focusRename = false;
    std::set<std::string> m_collapsed;
    bool m_sceneCollapsed = false;
    std::string m_outlineAnchor;
    /// Scene widgets of the palette dragged onto the stage.
    std::string m_paletteDrag;

    SnapshotHistory m_history{[this] { return SnapshotHistory::Snapshot{m_content, m_selection}; },
                              [this](SnapshotHistory::Snapshot s) { return restore(std::move(s)); }};
};

} // namespace b2op::ui
