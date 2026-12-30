#pragma once

#include "BlockPainter.h"
#include "blocks/Actions.h"
#include "blocks/Edit.h"
#include "blocks/Events.h"
#include "blocks/Layout.h"
#include "blocks/Library.h"
#include "blocks/Model.h"
#include "blocks/Serialize.h"
#include "blocks/Toolbox.h"
#include "ui/CanvasView.h"

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace b2op::ui
{

/// The block library in the app's language (or another one), read once from the resources.
std::shared_ptr<const blocks::Library> blockLibrary(std::string* error = nullptr, std::string_view language = {});

/// Blocks shown in a column beside the canvas, to drag into it: the toolbox's (on the left)
/// or the trash's (on the right). A workspace of their own, with labels and buttons between.
class BlockFlyout
{
  public:
    enum class Side
    {
        Left,
        Right,
    };
    /// `variables`: the program's, so blocks name them as there.
    void show(const std::shared_ptr<const blocks::Library>& library, const std::shared_ptr<BlockTextMeasurer>& text,
              std::vector<blocks::FlyoutItem> items, const blocks::Workspace* variables = nullptr);
    /// Only the blocks.
    void show(const std::shared_ptr<const blocks::Library>& library, const std::shared_ptr<BlockTextMeasurer>& text,
              const std::vector<blocks::Json>& states);
    void hide() { m_open = false; }
    bool isOpen() const { return m_open; }
    /// Draws it at one side of `area`, at most `maxShare` of its width (all of it from 1 on);
    /// returns its rectangle.
    ImRect draw(ImDrawList& draw, const ImRect& area, Side side, float scale, const BlockAreaColours& colours, float maxShare = 0.6f);
    /// The item of the block under a point, if any.
    std::optional<std::size_t> hit(ImVec2 screen) const;
    /// The item of the button under a point, if any.
    std::optional<std::size_t> hitButton(ImVec2 screen) const;
    const std::vector<blocks::FlyoutItem>& items() const { return m_items; }
    /// The block of an item, or null.
    blocks::Block* block(std::size_t index) const;
    /// Where an item is drawn: its top left on screen.
    ImVec2 screenPosition(std::size_t index) const;
    /// An item's rectangle on screen (a block's with the blocks below it).
    ImRect itemRect(std::size_t index) const;
    ImRect buttonRect(std::size_t index) const { return itemRect(index); }
    /// Scrolls so that an item shows (when drawn next).
    void reveal(std::size_t index) { m_reveal = index; }
    const ImRect& rect() const { return m_rect; }
    float scale() const { return m_view.scale; }
    /// Scrolls the list by pixels.
    void scrollBy(float pixels) { m_scroll += pixels; }

  private:
    bool m_open = false;
    std::unique_ptr<blocks::Workspace> m_workspace;
    std::unique_ptr<blocks::LayoutCache> m_layouts;
    BlockPainter m_painter;
    std::vector<blocks::FlyoutItem> m_items;
    /// Per item: its block (or null), its top left and size in flyout units.
    std::vector<blocks::Block*> m_blocks;
    std::vector<blocks::Point> m_at;
    std::vector<blocks::Point> m_size;
    double m_height = 0;
    double m_width = 0;
    float m_scroll = 0;
    std::optional<std::size_t> m_reveal;
    BlockView m_view;
    ImRect m_rect;
};

/// The blocks of a file, drawn as Blockly's zelos renderer draws them, and edited as in
/// Blockly: drag, connect, delete, undo. Whoever shows it writes the changes to the file
/// (revision(), markSaved()).
class BlockCanvas
{
  public:
    /// What the canvas needs from around it: the file's board, the project's hubs, settings.
    struct Environment
    {
        /// None: every block is offered, none gets a board warning.
        std::optional<blocks::ToolboxBoard> board;
        /// GPIOs of the board with their labels, all and the analog ones; empty: every GPIO.
        std::vector<std::pair<int, std::string>> pins;
        std::vector<std::pair<int, std::string>> analogPins;
        std::vector<std::string> hubNames;
        bool showAdvanced = true;
        /// Blockly's scale of the toolbox's blocks.
        float toolboxScale = 0.75f;
        // The board chip in the corner: its text, its tag ("auto", "this file"), its tooltip,
        // whether the board is known; clicking it calls `chooseBoard`.
        std::string boardLabel;
        std::string boardTag;
        std::string boardTooltip;
        bool boardKnown = true;
        std::function<void()> chooseBoard;
        /// The project's scenes, for scene and widget fields and the Scenes category.
        std::vector<blocks::SceneInfo> scenes;
        /// "Create scene" in the Scenes category.
        std::function<void()> createScene;
        /// The project's remote controller names, for remote name fields and the Remote category.
        std::vector<blocks::RemoteSymbol> remotes;
        /// "Create remote name…" in the Remote category.
        std::function<void()> createRemoteName;
        /// The page of the documentation about a type of block, or empty, and what shows it.
        std::function<std::string(const std::string& type)> helpPage;
        std::function<void(const std::string& page)> showHelp;

        bool sameAs(const Environment& other) const;
    };

    /// Its edits are steps of `scope`, which may hold others of the same file.
    explicit BlockCanvas(std::shared_ptr<undo::Scope> scope = undo::Scope::create());
    ~BlockCanvas();

    /// Every frame before draw(); takes effect when something changed.
    void setEnvironment(Environment environment);

    /// Shows the workspace JSON of a blocks file's header; loads again only when it changed
    /// (edits are dropped then). `remoteKind` gives the value kind of a remote control name
    /// for blocks of older files ("number", "bool", "text"; "" when unknown).
    void show(std::string_view workspaceJson, const std::function<std::string(const std::string&)>& remoteKind = {});
    /// The workspace now is what the file holds as `workspaceJson`: show() keeps it.
    void markSaved(std::string workspaceJson)
    {
        m_json = std::move(workspaceJson);
        m_savedRevision = m_history.revision();
    }
    /// Counts loads; with history().revision() it tells when the blocks changed.
    unsigned loads() const { return m_loads; }
    /// A block is being dragged: the edit is not finished yet.
    bool isDragging() const { return m_drag.has_value(); }
    /// The canvas in the rest of the window.
    void draw(bool darkArea);
    /// The plain mouse wheel zooms (the default, as in the web app), or else scrolls.
    void setWheelZooms(bool zooms) { m_view.setWheel(zooms ? CanvasView::Wheel::Zooms : CanvasView::Wheel::Scrolls); }
    /// Zoom buttons for a toolbar.
    void drawZoomControls();
    static float zoomControlsWidth();
    /// Shows the blocks from their top left again, at this zoom.
    void setZoom(float zoom)
    {
        m_startZoom = zoom;
        m_place = true;
    }
    float zoom() const { return m_view.zoom(); }

    /// Why the blocks can't be shown, or empty.
    const std::string& error() const { return m_error; }
    const blocks::LoadReport& report() const { return m_report; }
    blocks::Workspace* workspace() const { return m_workspace.get(); }
    blocks::History& history() { return m_history; }
    /// Whether the blocks differ from the file.
    bool isEdited() const { return m_history.revision() != m_savedRevision; }
    /// Blocks drawn in the last frame.
    int drawnBlocks() const { return m_painter.drawnBlocks(); }
    blocks::Block* selected() const;
    void select(blocks::Block* block);

    /// Where a point of a block (from its top left, in workspace units) was drawn last.
    std::optional<ImVec2> screenOf(std::string_view id, blocks::Point offset = {}) const;
    /// Where a connection was drawn last: "output", "previous", "next" or an input's name.
    std::optional<ImVec2> connectionScreen(std::string_view id, std::string_view which);
    /// Where a field was drawn last.
    std::optional<ImRect> fieldRect(std::string_view id, std::string_view field);
    /// The trash can on screen.
    ImVec2 trashCentre() const { return m_trashRect.GetCenter(); }
    /// Blocks thrown away, newest first.
    const std::deque<blocks::Json>& trash() const { return m_trash; }
    bool isTrashOpen() const { return m_flyout.isOpen(); }
    /// A point of a block in the trash's list on screen.
    ImVec2 flyoutBlock(std::size_t index, float dx, float dy) const
    {
        const ImVec2 at = m_flyout.screenPosition(index);
        return {at.x + dx * m_lastView.scale, at.y + dy * m_lastView.scale};
    }

    /// For tests: the editor of a text or number field ("" when none), the options of an
    /// open field menu (last frame), whether the rename/delete question shows, a comment's box
    /// (a block's bubble or one on the workspace, last frame), whether a warning shows.
    std::string editedField() const { return m_textEdit ? m_textEdit->blockId + "." + m_textEdit->field : std::string(); }
    const std::vector<ImRect>& menuOptions() const { return m_menuOptions; }
    bool isMenuOpen() const { return m_menu.has_value(); }
    bool isPromptOpen() const { return m_prompt.has_value(); }
    std::optional<ImRect> commentRect(std::string_view id) const
    {
        const auto it = m_bubbleRects.find(std::string(id));
        return it != m_bubbleRects.end() ? std::optional(it->second) : std::nullopt;
    }
    bool isWarningOpen(std::string_view id) const { return std::ranges::find(m_openWarnings, id) != m_openWarnings.end(); }
    /// Middle of a block's icon on screen.
    std::optional<ImVec2> iconScreen(std::string_view id, blocks::IconBox::Kind kind);

    /// For tests: the chips of the toolbox's categories by id (last frame), the open category
    /// ("" for none, "?" for the search), its items, where an item of its flyout is.
    std::optional<ImRect> chipRect(std::string_view category) const;
    const std::string& openCategory() const { return m_openCategory; }
    const std::vector<blocks::FlyoutItem>& toolboxItems() const { return m_toolbox.items(); }
    ImVec2 toolboxItem(std::size_t index, float dx, float dy) const
    {
        const ImVec2 at = m_toolbox.screenPosition(index);
        return {at.x + dx * m_toolbox.scale(), at.y + dy * m_toolbox.scale()};
    }
    ImRect toolboxButton(std::size_t index) const { return m_toolbox.buttonRect(index); }
    /// The search field (last frame).
    const ImRect& searchRect() const { return m_searchRect; }
    const ImRect& boardChipRect() const { return m_boardChipRect; }
    /// Opens a category's flyout ("" closes it).
    void openCategory(std::string_view id);

    void undo();
    void redo();
    /// Deletes the selected block (the blocks below it close the gap).
    void deleteSelected();

    /// The clipboard (Blockly's JSON as text, see blocks/Actions.h): the selected block with
    /// what is in its inputs. Paste puts it at `at` (workspace units), else where it was copied
    /// from when that shows, else in the middle of the view.
    void copySelected();
    void cutSelected();
    void paste(std::optional<blocks::Point> at = std::nullopt);
    /// A copy of the block next to it (Blockly's Duplicate).
    void duplicate(blocks::Block& block);
    /// Blockly's "Clean up blocks".
    void cleanUp();

    /// The keyboard's cursor: a block, or an empty place of it (`slot`: an input's name, or
    /// kNextSlot for below the block). The block is the selected one.
    static constexpr std::string_view kNextSlot = "\n";
    const std::string& cursorSlot() const { return m_slot; }
    /// Puts the cursor on an empty place of a block.
    void setCursor(blocks::Block* block, std::string_view slot = {});

    /// For tests: the open context menu's items (last frame: text, whether it can be chosen,
    /// rectangle), whether the searchable block list shows and what it lists, which of its
    /// items is chosen, whether a question (delete all) shows.
    struct MenuView
    {
        std::string text;
        bool enabled = true;
        ImRect rect;
    };
    const std::vector<MenuView>& contextMenuItems() const { return m_contextViews; }
    bool isContextMenuOpen() const { return m_contextMenu.has_value(); }
    bool isBlockListOpen() const { return m_blockList.has_value(); }
    const std::vector<blocks::FlyoutItem>& blockListItems() const { return m_listFlyout.items(); }
    std::optional<std::size_t> blockListChoice() const { return m_blockList ? std::optional(m_blockList->chosen) : std::nullopt; }
    ImRect blockListItem(std::size_t index) const { return m_listFlyout.itemRect(index); }
    bool isConfirmOpen() const { return m_confirm.has_value(); }

  private:
    struct Candidate
    {
        blocks::Connection* local = nullptr;
        blocks::Connection* neighbour = nullptr;
        double distance = 0;
    };
    struct Marker
    {
        std::string id;
        /// The marker plugs into `neighbour`; what was there before.
        blocks::Connection* neighbour = nullptr;
        blocks::Block* orphan = nullptr;
        /// Or a free stack plugs into the marker; where it was.
        blocks::Block* lower = nullptr;
        blocks::Point lowerPosition;
    };
    struct Drag
    {
        blocks::Block* block = nullptr;
        blocks::Point start;
        blocks::Point grab;
        blocks::Point position;
        std::optional<Candidate> candidate;
        bool overTrash = false;
    };
    struct Press
    {
        std::string blockId;
        ImVec2 at;
        std::optional<FieldHit> field;
        /// Pressed in a flyout, on the item with this index: the toolbox's or the trash's.
        std::optional<std::size_t> flyout;
        bool toolbox = false;
    };

    struct TextEdit
    {
        std::string blockId;
        std::string field;
        std::string buffer;
        bool focus = true;
    };
    struct Menu
    {
        std::string blockId;
        std::string field;
        ImVec2 at;
        float width = 0;
        bool open = true;
        /// The field's top: the menu goes above it when there is no room below.
        float top = 0;
        ImVec2 size;
    };
    struct VariablePrompt
    {
        std::string id;
        std::string buffer;
        std::string error;
        /// Delete with this many uses (confirm), else rename.
        std::size_t deleteUses = 0;
        bool open = true;
        bool refocus = false;
        /// Only a message (Blockly's alert()).
        std::string alert;
        /// A new variable of this type instead (with `create`): its title and text.
        bool create = false;
        std::string type;
        std::string title;
        std::string body;
    };
    struct BubbleDrag
    {
        std::string id;
        bool workspaceComment = false;
        bool resize = false;
        blocks::Point start;
        blocks::Point size;
        ImVec2 mouse;
        /// The saved place before (none: placed by itself).
        std::optional<blocks::Point> original;
    };

    /// A context menu's item.
    struct MenuEntry
    {
        std::string text;
        std::string shortcut;
        bool enabled = true;
        bool separator = false;
        std::function<void()> action;
    };
    struct ContextMenu
    {
        ImVec2 at;
        std::vector<MenuEntry> entries;
        bool open = true;
    };
    /// The searchable block list (Ctrl+Space).
    struct BlockList
    {
        ImVec2 at;
        std::string query;
        std::size_t chosen = 0;
        bool focus = true;
        bool open = true;
        bool refresh = true;
    };
    struct Confirm
    {
        std::string text;
        std::function<void()> action;
        bool open = true;
    };

    void load();
    void measure(blocks::Point& min, blocks::Point& max);
    void drawOverlays(const BlockView& view, const ImRect& canvas);
    void drawTextEdit(const BlockView& view);
    void drawMenu();
    void drawVariablePrompt();
    void drawBubbles(const BlockView& view, const ImRect& canvas);
    /// Middle of a block's comment icon, in workspace units.
    blocks::Point commentAnchor(blocks::Block& block) const;
    /// Where a comment's bubble goes when it opens, from the anchor.
    blocks::Point bubblePlace(blocks::Block& block, blocks::Point anchor, blocks::Point size, const BlockView& view, const ImRect& canvas);
    void drawWorkspaceComments(const BlockView& view);
    /// Opens the editor of a field (text) or its menu (dropdowns).
    void editField(blocks::Block& block, const blocks::Field& field, const ImRect& rect);
    /// The next field after this one that can be typed into or chosen, or none.
    std::optional<std::pair<std::string, std::string>> nextField(const blocks::Block& block, std::string_view field) const;
    void commitText();
    /// Icon of a block at a point: its kind.
    std::optional<blocks::IconBox::Kind> hitIcon(blocks::Block& block, ImVec2 screen);
    void afterChange();
    void handleInput(const BlockView& view, const ImRect& canvas);
    void startDrag(blocks::Block& block, const BlockView& view, ImVec2 mouse, bool heal);
    void updateDrag(const BlockView& view, ImVec2 mouse, const ImRect& canvas);
    void endDrag();
    void cancelDrag();
    void click(const Press& press);

    /// Absolute position of a connection in workspace units, from the last layout.
    std::optional<blocks::Point> connectionPosition(const blocks::Connection& connection, blocks::Point offset = {});
    std::optional<Candidate> findCandidate();
    bool dragChecks(const blocks::Connection& local, const blocks::Connection& neighbour) const;
    void placeMarker(const Candidate& candidate);
    void removeMarker();
    /// Blockly's bumpNeighbours(): loose blocks too close to the stack's connections move away.
    void bumpNeighbours(blocks::Block& root);
    void addToTrash(const blocks::Block& block);

    // Menus, clipboard, keyboard
    /// Where every block is now, in workspace units (also blocks not drawn yet).
    std::unordered_map<const blocks::Block*, blocks::Point> currentPositions() const;
    blocks::Point positionOf(const blocks::Block& block) const;
    /// Blockly's moveBlockToNotConflict(): a new block moves down and right until it neither
    /// covers another one exactly nor is near a connection it could take.
    void moveToFreePlace(blocks::Block& block);
    /// A new block from Blockly JSON: at `at`, maybe moved to a free place, selected.
    blocks::Block& placeNew(const blocks::Json& state, blocks::Point at, bool freePlace);
    /// Blockly's checkAndDelete() of a block: into the trash, the blocks below close the gap.
    void deleteBlock(blocks::Block& block);
    void openContextMenu(ImVec2 at, blocks::Block* block, std::optional<std::size_t> toolboxItem);
    std::vector<MenuEntry> blockMenu(blocks::Block& block);
    std::vector<MenuEntry> workspaceMenu(blocks::Point at);
    std::vector<MenuEntry> flyoutMenu(blocks::Block& block);
    void drawContextMenu();
    void drawConfirm();
    void handleKeys();
    /// Moves the cursor (arrow keys).
    void moveCursor(ImGuiKey key);
    /// Scrolls the view so the cursor shows.
    void revealCursor();
    /// Centres the view on a block.
    void centreOn(blocks::Block& block);
    /// Opens the first field of the cursor's block (or its slot's shadow); false when none.
    bool editCursorField();
    /// The cursor's place on screen (last frame).
    std::optional<ImRect> cursorRect();
    void drawCursor(ImDrawList& draw);
    void openBlockList();
    void drawBlockList(const BlockAreaColours& colours);
    /// Puts a new block where the cursor is if it fits there, else next to it.
    void insertAtCursor(const blocks::Json& state);
    /// Shows help about a block; empty if there is none.
    std::function<void()> helpAction(const blocks::Block& block) const;
    /// Blockly's deleteVariable button: asks when it is used more than once, refuses a
    /// function's parameter.
    void askDeleteVariable(const std::string& id);
    ImRect trashRect(const ImRect& canvas) const;
    void drawTrash(ImDrawList& draw, const ImRect& canvas, bool hot);

    std::string m_json;
    std::string m_language;
    unsigned m_loads = 0;
    std::function<std::string(const std::string&)> m_remoteKind;
    std::shared_ptr<const blocks::Library> m_library;
    std::unique_ptr<blocks::Workspace> m_workspace;
    std::shared_ptr<BlockTextMeasurer> m_text;
    std::unique_ptr<blocks::LayoutCache> m_layouts;
    blocks::History m_history;
    std::unique_ptr<blocks::Edits> m_edits;
    std::uint64_t m_savedRevision = 0;
    BlockPainter m_painter;
    CanvasView m_view;
    blocks::LoadReport m_report;
    std::string m_error;
    bool m_place = true;
    int m_placeFrames = 0;
    float m_startZoom = 0;
    bool m_fit = false;

    std::string m_selected;
    std::optional<Press> m_press;
    std::optional<Drag> m_drag;
    std::optional<Marker> m_marker;
    blocks::Block* m_replaced = nullptr;
    bool m_panning = false;
    std::deque<blocks::Json> m_trash;
    BlockFlyout m_flyout;
    BlockView m_lastView;
    /// Workspace point at the content's top left in the last frame.
    blocks::Point m_contentOrigin;
    bool m_hasContentOrigin = false;
    ImRect m_trashRect;
    std::optional<TextEdit> m_textEdit;
    std::optional<Menu> m_menu;
    std::optional<VariablePrompt> m_prompt;
    std::optional<BubbleDrag> m_bubbleDrag;
    /// Blocks whose warning shows.
    std::vector<std::string> m_openWarnings;
    /// Screen areas of the comment boxes and editors: clicks there are theirs (last frame).
    std::vector<ImRect> m_overlays;
    std::vector<ImRect> m_nextOverlays;
    std::uint64_t m_rulesRevision = 0;
    /// Where comment icons were (to move their bubbles along), and bubbles that placed
    /// themselves, from the icon.
    std::unordered_map<std::string, blocks::Point> m_commentAnchors;
    std::unordered_map<std::string, blocks::Point> m_bubbleOffsets;
    std::unordered_map<std::string, ImRect> m_bubbleRects;
    std::vector<ImRect> m_menuOptions;
    std::string m_slot;
    std::optional<ContextMenu> m_contextMenu;
    std::vector<MenuView> m_contextViews;
    std::optional<BlockList> m_blockList;
    BlockFlyout m_listFlyout;
    std::optional<Confirm> m_confirm;
    ImRect m_canvasRect;
    bool m_darkArea = false;
    /// The canvas takes the keyboard again (after the block list).
    bool m_focusCanvas = false;
    bool m_revealCursor = false;

    // Toolbox
    void drawToolbox(const BlockAreaColours& colours, float height);
    /// Lists the open category's blocks (or the search's) again.
    void refreshToolbox();
    void toolboxButton(const blocks::FlyoutItem& item);
    blocks::FlyoutOptions flyoutOptions() const;
    void applyEnvironment();
    void drawBoardChip(const ImRect& canvas);
    Environment m_environment;
    std::string m_openCategory;
    std::string m_search;
    BlockFlyout m_toolbox;
    std::vector<std::pair<std::string, ImRect>> m_chipRects;
    ImRect m_toolboxRect;
    ImRect m_searchRect;
    ImRect m_boardChipRect;
    std::string m_preferredStrip;
    std::uint64_t m_toolboxRevision = 0;
    std::shared_ptr<const blocks::Library> m_english;
};

} // namespace b2op::ui
