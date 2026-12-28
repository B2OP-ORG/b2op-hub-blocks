#pragma once

#include "projects/SnapshotHistory.h"

#include "projects/scene/PartsDock.h"
#include "projects/scene/SceneEditorState.h"

#include "remote/Edit.h"
#include "remote/Inputs.h"
#include "remote/Layout.h"
#include "remote/Sessions.h"
#include "ui/CanvasView.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace b2op::project
{
class OpenProject;
struct ProjectFile;
} // namespace b2op::project

namespace b2op::ui
{

class ProjectUi;

/// The editor of a remote controller layout (a `.remote` file; a port of the web app's
/// RemoteView.tsx in edit mode): a canvas that grows with its widgets, placing from the palette,
/// moving and resizing on the grid, turning with snapping, several widgets selected, aligning,
/// copy and paste; the palette and the properties as dockable parts. Every change writes the
/// file and is one step of its undo history. Preview shows the finished controller without a hub;
/// run mode starts by itself while a program with this layout runs on a hub (remote::Sessions)
/// and ends with it.
class RemoteEditor
{
  public:
    RemoteEditor(ProjectUi& ui, std::string documentId);
    ~RemoteEditor();

    /// The parts and their arrangement at first (SceneEditorState).
    static const std::vector<std::string>& parts();
    static SceneEditorState::Layout defaultLayout();

    /// Undo, redo and the parts, for the document's toolbar.
    void drawToolbar();
    static float toolbarWidth();
    /// Zoom and Fit.
    void drawZoomControls();
    static float zoomControlsWidth();
    /// Everything below the toolbar.
    void draw(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path);

    /// The layout as last read; none when the file does not read (error()).
    const std::optional<remote::Layout>& layout() const { return m_layout; }
    const std::string& error() const { return m_error; }
    const std::set<std::string>& selection() const { return m_selection; }
    void select(std::set<std::string> uids) { m_selection = std::move(uids); }
    bool hasFocus() const { return m_focused; }
    /// Where a point of the layout was on the screen in the last frame.
    ImVec2 toScreen(remote::Vec p) const;
    remote::Vec toLayout(ImVec2 screen) const;
    CanvasView& canvas() { return m_view; }

    // ── Editing, also for tests ──────────────────────────────────────────────────────────

    /// Writes `next` to the file as one undo step; `coalesce`: quick repeats are one step.
    void commit(remote::Layout next, const std::optional<std::string>& coalesce = std::nullopt);
    /// Merges `patch` into a widget (null members are removed); quick repeats of the same
    /// fields are one step.
    void update(const std::string& uid, const base::Json& patch);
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
    void alignSelected(remote::Align align);
    /// Adds a widget below the others, as a click on the palette does.
    void addFromPalette(const std::string& kind);
    /// Adds a widget with its top-left corner at a point of the layout.
    void addAt(const std::string& kind, double x, double y);
    /// Moves the widgets to the top-left corner and zooms to show them all.
    void fit();
    /// The layout and the files that use it.
    void setFiles(std::vector<std::string> files);

    // ── Preview: the finished controller; controls react, nothing is sent ────────────────

    bool isPreview() const { return m_preview; }
    void setPreview(bool preview);

    // ── Run mode: a program with this layout runs on a hub ───────────────────────────────

    /// Takes the state of the hubs' controllers; also done at the start of each frame.
    void followSessions();
    /// A program with this layout runs (or starts) on a hub.
    bool isLive() const { return !m_shownKey.empty(); }
    /// Preview or run mode: the finished controller instead of the editor.
    bool isShowing() const { return m_preview || isLive(); }
    /// Controls react: preview, or the program runs (not while it starts).
    bool takesInput() const { return m_preview || (isLive() && m_phase == remote::Phase::Running); }
    /// Hubs this controller is live on, in the order they connected.
    const std::vector<std::string>& liveHubs() const { return m_liveKeys; }
    /// The hub whose values are shown and set; empty when not live.
    const std::string& shownHub() const { return m_shownKey; }
    /// Shows the controller of another live hub (the switch above the canvas).
    void showHub(const std::string& key);

    /// The controls' values shown, by name; none in edit mode.
    const std::map<std::string, base::Json>* values() const;
    /// A control takes a value (from the pointer or a key); `merge`: one of many while dragging.
    void setControl(const std::string& name, base::Json value, bool merge);
    /// What an indicator shows: a sample value in preview, the program's message in run mode.
    std::optional<base::Json> indicatorValue(const remote::Widget& w) const;
    /// The widget whose control takes the keys.
    const std::string& focusedWidget() const { return m_focusedWidget; }
    /// The text input being typed into, or empty.
    const std::string& editingText() const { return m_editingText; }
    /// Back to rest: sliders that spring back, held buttons, joysticks (focus lost, pointer gone).
    void releaseControls();
    /// Each frame its tab is hidden: what is held lets go.
    void hidden();

    // ── Keyboard and gamepad (kept in the app's data, not in the file) ───────────────────

    /// A widget's keys and gamepad inputs (remote/Inputs.h); empty for none.
    remote::Assignment assignment(const std::string& uid) const;
    /// Sets one slot; an empty input removes it.
    void assign(const std::string& uid, const std::string& slot, const std::string& input);
    /// Waits for a key for a slot, as its field in the properties does when clicked (the widget's
    /// properties must be shown).
    void captureKey(const std::string& uid, const std::string& slot)
    {
        m_captureUid = uid;
        m_captureSlot = slot;
    }
    /// The slot that waits for a key ("Press a key…"), or empty.
    const std::string& capturingSlot() const { return m_captureSlot; }

  private:
    /// Undo and redo: shows another content. False in the middle of a drag.
    bool restore(SnapshotHistory::Snapshot snapshot);
    enum class Drag
    {
        None,
        Pending,
        Move,
        Resize,
        Rotate,
        Band,
    };
    enum class Grab
    {
        None,
        Resize,
        Rotate,
    };
    void sync(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path);
    const remote::Layout& shown() const { return m_dragLayout ? *m_dragLayout : *m_layout; }
    bool hasConflict(const remote::Widget& w) const;
    void drawCanvas(ImVec2 size);
    void drawWidgets(ImDrawList& draw);
    Grab grabAt(const remote::Widget& w, ImVec2 mouse) const;
    ImVec2 rotateHandle(const remote::Widget& w) const;
    void drawHandles(ImDrawList& draw, const remote::Widget& w);
    void handlePointer(bool hovered, bool active);
    void contextMenu();
    void handleKeys();
    // RemoteEditorLive.cpp: preview (and later run) mode.
    enum class Hold
    {
        None,
        Slider,
        Switch,
        Button,
        Joystick,
        Field,
        Send,
    };
    struct Grip
    {
        std::string uid;
        Hold hold = Hold::None;
    };
    Grip controlAt(ImVec2 mouse) const;
    void handleLive(bool hovered, bool active);
    void dragControl(const remote::Widget& w, Hold hold, ImVec2 mouse);
    void releaseGrip(Grip grip, bool inside);
    /// Fingers on a touchscreen, each holding a control of its own.
    void handleFingers(const ImRect& canvas);
    /// Keys and gamepad inputs assigned to the controls.
    void applyInputs();
    bool keyBound(ImGuiKey key) const;
    void drawInputProperties(const remote::Widget& w);
    void keyField(const remote::Widget& w, const std::string& slot, const std::string& label);
    void liveKeys();
    void drawTextField();
    void drawStatus();
    void drawParts(const std::string& id);
    void drawPalette();
    void drawProperties();
    void drawWidgetProperties(const remote::Widget& w);
    void drawLayoutProperties();

    ProjectUi& m_ui;
    std::string m_documentId;

    // The file.
    int m_project = 0;
    std::string m_path;
    std::string m_stateKey;
    bool m_readOnly = false;
    std::string m_content;
    std::optional<remote::Layout> m_layout;
    std::string m_error;
    std::set<std::string> m_selection;
    /// Every remote name of the project and the clashes between them.
    std::vector<remote::Symbol> m_symbols;
    remote::Conflicts m_conflicts;
    unsigned m_symbolsRevision = ~0u;

    // The canvas.
    CanvasView m_view;
    remote::Bounds m_bounds;
    bool m_haveBounds = false;
    std::optional<remote::Vec> m_pendingFit;
    Drag m_drag = Drag::None;
    ImVec2 m_dragStart{};
    remote::Layout m_dragFrom;
    std::optional<remote::Layout> m_dragLayout;
    std::string m_pressed;
    bool m_pressedWasSelected = false;
    /// Rotate: where the press was, from the widget's centre (layout units, screen-aligned).
    remote::Vec m_pivot;
    std::optional<double> m_rotateLabel;
    bool m_canvasFocused = false;
    bool m_focused = false;

    PartsDock m_dock;

    // Preview.
    bool m_preview = false;
    std::map<std::string, base::Json> m_previewValues;
    /// What the pointer holds.
    std::optional<Grip> m_grip;
    /// Left drag on the background pans.
    bool m_backgroundPan = false;
    std::string m_focusedWidget;
    /// Keys held on the focused widget (slider steps, button).
    std::optional<ImGuiKey> m_heldKey;
    std::string m_editingText;
    bool m_focusText = false;
    /// What was typed into each text input, kept after sending.
    std::map<std::string, std::string> m_drafts;

    // Fingers by id: the control each holds (none: it pans), and where it was.
    struct FingerGrip
    {
        Grip grip;
        ImVec2 last{};
    };
    std::map<std::uint64_t, FingerGrip> m_fingerGrips;
    remote::InputMapper m_mapper;
    /// Keys taken by assignments now (ImGui names), which focused widgets leave alone.
    std::map<std::string, std::vector<std::string>> m_boundKeys;
    std::string m_captureUid;
    std::string m_captureSlot;
    /// A key was assigned in this frame: it does nothing else.
    bool m_captureEnded = false;

    // Run mode.
    std::vector<std::string> m_liveKeys;
    /// Picked in the switch; the first live hub when it is not live.
    std::string m_viewKey;
    std::string m_shownKey;
    remote::Phase m_phase = remote::Phase::Idle;

    SnapshotHistory m_history{[this] { return SnapshotHistory::Snapshot{m_content, m_selection}; },
                              [this](SnapshotHistory::Snapshot s) { return restore(std::move(s)); }};
};

} // namespace b2op::ui
