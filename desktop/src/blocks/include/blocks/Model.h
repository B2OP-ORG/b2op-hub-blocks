#pragma once

#include "blocks/Library.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// A workspace of blocks, as Blockly keeps it: blocks with inputs, fields and connections,
// variables and comments. Changes that the block types themselves make (more inputs for an
// "else if", a statement block that becomes a value block, …) are in Behaviours.cpp.
namespace b2op::blocks
{

class Block;
class Workspace;
class History;
struct Event;

struct Point
{
    double x = 0;
    double y = 0;
};

enum class ConnectionType
{
    /// Of a value block, to its parent.
    Output,
    /// Of a statement block, to the block above.
    Previous,
    /// Of a statement block, to the block below.
    Next,
    /// Of a value input, to a child.
    Value,
    /// Of a statement input, to the first child.
    Statement,
};

class Connection
{
  public:
    Connection(ConnectionType type, Block& owner, Check check) : m_type(type), m_owner(&owner), m_check(std::move(check)) {}

    ConnectionType type() const { return m_type; }
    Block& owner() const { return *m_owner; }
    const Check& check() const { return m_check; }
    void setCheck(Check check) { m_check = std::move(check); }
    /// Below this connection (child) for next and input connections, above it (parent) for
    /// output and previous connections.
    Block* target() const { return m_target; }
    /// The connection at the other end.
    Connection* targetConnection() const;
    /// Whether this one leads down to a child.
    bool isParentSide() const { return m_type == ConnectionType::Next || m_type == ConnectionType::Value || m_type == ConnectionType::Statement; }

    /// Blockly JSON of the shadow block this connection shows when nothing else is there;
    /// null for none.
    const Json& shadowState() const { return m_shadowState; }

  private:
    friend class Block;
    friend class Workspace;
    ConnectionType m_type;
    Block* m_owner;
    Check m_check;
    Block* m_target = nullptr;
    Json m_shadowState;
};

class Field
{
  public:
    Field(std::string name, FieldKind kind, const FieldSpec* spec) : m_name(std::move(name)), m_kind(kind), m_spec(spec) {}
    /// A label; with a name, a block type can change its text later.
    static std::unique_ptr<Field> label(std::string name, std::string text);
    /// A picture: "plus" or "minus" for those buttons, else a quote mark or the like that
    /// `value` stands in for. With a name, the block's shape changes when it is clicked.
    static std::unique_ptr<Field> image(std::string value, float width, float height, std::string name = {});
    /// A text field a block type makes itself (the plugin's parameter names).
    static std::unique_ptr<Field> text(std::string name, std::string value);

    /// Empty for plain labels and pictures.
    const std::string& name() const { return m_name; }
    FieldKind kind() const { return m_kind; }
    /// Null for plain labels and pictures.
    const FieldSpec* spec() const { return m_spec; }
    /// Whether it is saved with the block.
    bool isSerializable() const { return !m_name.empty() && m_kind != FieldKind::Label && m_kind != FieldKind::Image; }

    /// The value as text: a label's or text field's text, a dropdown's value, a variable's id,
    /// a number as JavaScript writes it, "TRUE"/"FALSE" for a checkbox.
    const std::string& value() const { return m_value; }
    double number() const { return m_number; }
    /// Size of a picture.
    float width() const { return m_width; }
    float height() const { return m_height; }

  private:
    friend class Block;
    friend class Workspace;
    std::string m_name;
    FieldKind m_kind;
    const FieldSpec* m_spec;
    std::string m_value;
    double m_number = 0;
    float m_width = 0;
    float m_height = 0;
};

class Input
{
  public:
    Input(InputType type, std::string name) : m_type(type), m_name(std::move(name)) {}

    InputType type() const { return m_type; }
    const std::string& name() const { return m_name; }
    Align align() const { return m_align; }
    Input& setAlign(Align align)
    {
        m_align = align;
        return *this;
    }
    bool isVisible() const { return m_visible; }
    void setVisible(bool visible) { m_visible = visible; }
    const std::vector<std::unique_ptr<Field>>& fields() const { return m_fields; }
    /// Value and statement inputs have one.
    Connection* connection() const { return m_connection.get(); }
    Input& setCheck(Check check);

    /// Adds plain text (nothing for an empty text, as Blockly).
    Input& appendLabel(std::string text);
    Field& appendField(std::unique_ptr<Field> field);
    Field& insertField(std::size_t index, std::unique_ptr<Field> field);
    void removeField(std::string_view name);

  private:
    friend class Block;
    void touch();
    Block* m_owner = nullptr;
    InputType m_type;
    std::string m_name;
    Align m_align = Align::Left;
    bool m_visible = true;
    std::vector<std::unique_ptr<Field>> m_fields;
    std::unique_ptr<Connection> m_connection;
};

/// A comment on a block (Blockly's comment icon).
struct BlockComment
{
    std::string text;
    bool pinned = false;
    double width = 160;
    double height = 80;
    std::optional<Point> position;
};

class Block
{
  public:
    Block(Workspace& workspace, const BlockType* type, std::string typeName, std::string id);
    ~Block();
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;

    Workspace& workspace() const { return *m_workspace; }
    const std::string& id() const { return m_id; }
    const std::string& type() const { return m_typeName; }
    /// Null for a type this program does not know: a placeholder that keeps the block's JSON.
    const BlockType* definition() const { return m_type; }
    bool isPlaceholder() const { return m_type == nullptr; }
    /// The complete JSON of a placeholder, without its next blocks.
    const Json& placeholderJson() const { return m_placeholder; }
    void setPlaceholderJson(Json json) { m_placeholder = std::move(json); }

    // ── Shape ──
    const std::vector<std::unique_ptr<Input>>& inputs() const { return m_inputs; }
    Input* input(std::string_view name) const;
    Field* field(std::string_view name) const;
    Input& appendInput(InputType type, std::string name);
    /// Blockly's removeInput(); a missing input is an error unless `quiet`.
    bool removeInput(std::string_view name, bool quiet = false);
    /// Moves an input in front of another, or to the end without `before`.
    void moveInputBefore(std::string_view name, std::optional<std::string_view> before);

    Connection* output() const { return m_output.get(); }
    Connection* previous() const { return m_previous.get(); }
    Connection* next() const { return m_next.get(); }
    void setOutput(bool on, Check check = std::nullopt);
    void setPrevious(bool on, Check check = std::nullopt);
    void setNext(bool on, Check check = std::nullopt);

    // ── Tree ──
    /// The block this one is plugged into, or null for a stack's first block.
    Block* parent() const;
    /// The connection of the parent this block is plugged into.
    Connection* parentConnection() const;
    Block* root();
    /// Next block in a stack.
    Block* nextBlock() const { return m_next ? m_next->target() : nullptr; }
    /// Blocks in the inputs and below, in Blockly's order (inputs first, then next).
    std::vector<Block*> children() const;
    /// This block and every block below it.
    void forEachDescendant(const std::function<void(Block&)>& visit);

    // ── State ──
    bool isShadow() const { return m_shadow; }
    bool isCollapsed() const { return m_collapsed; }
    void setCollapsed(bool collapsed);
    bool isEnabled() const { return m_disabledReasons.empty(); }
    const std::vector<std::string>& disabledReasons() const { return m_disabledReasons; }
    void setDisabledReason(bool disabled, const std::string& reason);
    bool isDeletable() const { return m_deletable; }
    bool isMovable() const { return m_movable; }
    bool isEditable() const { return m_editable; }
    void setDeletable(bool on) { m_deletable = on; }
    void setMovable(bool on) { m_movable = on; }
    void setEditable(bool on) { m_editable = on; }
    void setShadow(bool shadow) { m_shadow = shadow; }
    /// Inputs side by side; Blockly's default for blocks that don't say.
    bool inputsInline() const;
    std::optional<bool> inputsInlineSetting() const { return m_inputsInline; }
    void setInputsInline(bool inline_);
    const std::optional<std::string>& data() const { return m_data; }
    void setData(std::optional<std::string> data) { m_data = std::move(data); }
    const std::optional<BlockComment>& comment() const { return m_comment; }
    void setComment(std::optional<BlockComment> comment);
    /// What is wrong with the block, shown by a warning icon; empty for nothing.
    const std::string& warning() const { return m_warning; }
    void setWarning(std::string warning)
    {
        if (warning == m_warning)
            return;
        m_warning = std::move(warning);
        touch();
    }
    /// A stand-in drawn while dragging where the block would go (Blockly's insertion marker).
    /// Never saved.
    bool isInsertionMarker() const { return m_insertionMarker; }
    void setInsertionMarker(bool marker) { m_insertionMarker = marker; }
    /// Tells the workspace that the block's own shape or text changed.
    void touch();
    /// Position of a stack's first block in workspace units.
    Point position() const { return m_position; }
    void setPosition(Point position) { m_position = position; }
    /// Output shape for the renderer (round, hexagon, square), or nothing for the default.
    std::optional<int> outputShape() const { return m_type ? m_type->outputShape : std::nullopt; }
    const std::string& styleName() const;

    // ── Fields ──
    std::string fieldValue(std::string_view name) const;
    /// Sets a field as Blockly's setFieldValue(): the value is checked and may be changed
    /// (numbers rounded, names made unique) or refused; the block type may change its shape.
    /// Returns whether the field took a value.
    bool setFieldValue(std::string_view name, const Json& value);
    /// Sets a field's text without any checks, as a block type does with its own labels.
    void setFieldText(std::string_view name, std::string text);
    /// The text the field shows.
    std::string fieldText(const Field& field) const;

    /// State of block types that change their shape, kept the way they keep it in Blockly
    /// (itemCount, elseIfCount, …).
    Json& state() { return m_state; }
    const Json& state() const { return m_state; }

    /// Parts of the block's JSON that did not fit, written back as they were.
    struct Kept
    {
        /// Members this program doesn't know.
        Json members = Json::object();
        /// Fields the block has no (saved) field for.
        Json fields = Json::object();
        /// Connections of inputs the block doesn't have.
        Json inputs = Json::object();
        /// Blocks that don't fit into an input the block has, by input name.
        Json blocks = Json::object();
        /// What came after the block but couldn't be attached: a whole connection when the
        /// block has no next connection, else the block.
        Json next;
    };
    Kept& kept() { return m_kept; }
    const Kept& kept() const { return m_kept; }
    /// Whether anything of the file is kept but not shown.
    bool hasKeptParts() const;

  private:
    friend class Workspace;
    void buildFromType();

    Workspace* m_workspace;
    const BlockType* m_type;
    std::string m_typeName;
    std::string m_id;
    std::vector<std::unique_ptr<Input>> m_inputs;
    std::unique_ptr<Connection> m_output;
    std::unique_ptr<Connection> m_previous;
    std::unique_ptr<Connection> m_next;
    bool m_shadow = false;
    bool m_insertionMarker = false;
    std::string m_warning;
    bool m_collapsed = false;
    bool m_deletable = true;
    bool m_movable = true;
    bool m_editable = true;
    std::optional<bool> m_inputsInline;
    std::vector<std::string> m_disabledReasons;
    std::optional<std::string> m_data;
    std::optional<BlockComment> m_comment;
    Point m_position;
    Json m_state = Json::object();
    Kept m_kept;
    Json m_placeholder;
};

struct Variable
{
    std::string name;
    std::string id;
    std::string type;
};

/// Variables grouped by type in the order the types appeared, as Blockly's VariableMap.
class VariableMap
{
  public:
    const Variable* byId(std::string_view id) const;
    /// Names compare as in Blockly: without case.
    const Variable* byName(std::string_view name, std::string_view type) const;
    /// Every variable, type by type.
    std::vector<const Variable*> all() const;
    const Variable& add(Variable variable);
    /// Where a variable is: its type's place and its place among that type's (for undo).
    std::optional<std::pair<std::size_t, std::size_t>> placeOf(std::string_view id) const;
    /// Adds a variable at a place it had (as far as the list allows).
    const Variable& add(Variable variable, std::pair<std::size_t, std::size_t> place);
    Variable* find(std::string_view id);
    void remove(std::string_view id);
    void clear() { m_types.clear(); }
    bool empty() const { return m_types.empty(); }

  private:
    std::vector<std::pair<std::string, std::vector<Variable>>> m_types;
};

struct WorkspaceComment
{
    std::string id;
    std::string text;
    Point position;
    double width = 0;
    double height = 0;
    bool collapsed = false;
    bool editable = true;
    bool movable = true;
    bool deletable = true;
};

/// Board, scenes, remote names and hubs, for the fields that list them. All optional.
/// The board a file is written for, as far as blocks care (src/blocks/boardFeatures.ts).
struct ToolboxBoard
{
    /// Its name in warnings.
    std::string label;
    /// "lpf2", "lcd", … (HELLO features).
    std::vector<std::string> features;
    /// It has GPIOs a program may use.
    bool hasPins = false;
};

/// A widget of a scene, as block generators see it (src/scene/registry.ts).
struct SceneWidgetInfo
{
    std::string name;
    /// "label", "button", … (src/scene/model.ts SceneKind).
    std::string kind;
    bool operator==(const SceneWidgetInfo&) const = default;
};

struct SceneInfo
{
    /// Python module path: "menu", "screens.menu".
    std::string module;
    std::vector<SceneWidgetInfo> widgets;
    bool operator==(const SceneInfo&) const = default;
};

/// Value types of remote names, as the hub protocol numbers them.
enum class RemoteType
{
    Int = 0,
    Float = 1,
    Bool = 2,
    Str = 3,
};

/// A remote controller name a layout defines (src/remote/layout.ts RemoteSymbol).
struct RemoteSymbol
{
    std::string name;
    int id = 0;
    RemoteType type = RemoteType::Int;
    /// "control" or "indicator".
    std::string role;
    bool operator==(const RemoteSymbol&) const = default;
};

struct FieldProviders
{
    /// The board's GPIOs with their labels ("BOOT"), or nothing for an unknown board.
    std::function<std::vector<std::pair<int, std::string>>(bool adcOnly)> pins;
    /// The board, for warnings on blocks it can't run; none: every block is fine.
    std::optional<ToolboxBoard> board;
    /// Names of the project's hubs (the "to hub" field of messages).
    std::function<std::vector<std::string>()> hubNames;
    /// The project's scenes with their widgets (scene and widget fields); none: what a field
    /// has is all it offers, and it gets no warning.
    std::function<std::vector<SceneInfo>()> scenes;
    /// The project's remote controller names (remote name fields); none: what a field has is
    /// all it offers, and it gets no warning.
    std::function<std::vector<RemoteSymbol>()> remotes;
};

/// What is wrong with a scene or widget field's value (the web app's FieldSceneRef.problem()),
/// or empty. Needs providers.scenes.
std::string sceneRefProblem(const Library& library, const FieldSpec& spec, std::string_view value, const std::vector<SceneInfo>& scenes);
/// The values a scene or widget field offers: "menu", or "menu.label0" of the kinds it takes.
std::vector<std::string> sceneRefChoices(const Library& library, const FieldSpec& spec, const std::vector<SceneInfo>& scenes);

/// The names a remote name field lists (src/blocks/defs/remote.ts FieldRemoteName.symbols()).
std::vector<RemoteSymbol> remoteFieldSymbols(const FieldSpec& spec, const std::vector<RemoteSymbol>& remotes);
/// Whether a remote name field's value is one of them.
bool remoteNameDefined(const FieldSpec& spec, std::string_view value, const std::vector<RemoteSymbol>& remotes);
/// The warning of a block with a remote name field ("remote_name_warning"), or empty.
std::string remoteNameProblem(const FieldSpec& spec, std::string_view value, const std::vector<RemoteSymbol>& remotes);
/// "number", "bool" or "text" (src/blocks/remoteKinds.ts remoteValueKind()).
std::string remoteValueKind(RemoteType type);

class Workspace
{
  public:
    explicit Workspace(std::shared_ptr<const Library> library);
    ~Workspace();
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;

    const Library& library() const { return *m_library; }
    const std::shared_ptr<const Library>& libraryPointer() const { return m_library; }

    /// A block of `type` as a new one from the toolbox would be, with an unused id. Unknown
    /// types give a placeholder.
    Block& newBlock(std::string_view type, std::string_view id = {});
    void deleteBlock(Block& block);
    Block* blockById(std::string_view id) const;
    /// First blocks of stacks, in the order they came.
    const std::vector<Block*>& topBlocks() const { return m_topBlocks; }
    std::size_t blockCount() const { return m_blocks.size(); }
    void clear();

    /// Connects `child` (by its output or previous connection) to `connection`. The block that
    /// was there goes below `child` if it can (statements), else becomes a stack of its own;
    /// a shadow there is removed.
    bool connect(Connection& connection, Block& child);
    /// Takes a block (with everything below it) off its parent; it becomes a stack's first
    /// block. A shadow comes back where it was.
    void disconnect(Block& child);
    /// Sets the shadow a connection shows when it is empty (null: none).
    void setShadowState(Connection& connection, const Json& state);

    VariableMap& variables() { return m_variables; }
    const VariableMap& variables() const { return m_variables; }
    /// Gives a variable another name (Blockly's renameVariableById, without the blocks' events).
    void renameVariable(std::string_view id, std::string name);
    /// Blockly's Variables.getOrCreateVariablePackage().
    const Variable& getOrCreateVariable(std::string_view id, std::optional<std::string_view> name, std::string_view type);

    std::vector<WorkspaceComment>& comments() { return m_comments; }
    const std::vector<WorkspaceComment>& comments() const { return m_comments; }

    /// Top-level members of the workspace JSON this program does not know.
    Json& unknownMembers() { return m_unknown; }
    const Json& unknownMembers() const { return m_unknown; }

    /// Where changes are recorded for undo (none: not recorded).
    void setHistory(History* history) { m_history = history; }
    History* history() const { return m_history; }
    /// Records an event, unless recording is off.
    void record(Event event);
    bool recording() const;
    /// Recording is off while one of these lives (undo, previews while dragging).
    class Quiet
    {
      public:
        explicit Quiet(Workspace& workspace) : m_workspace(workspace) { ++m_workspace.m_quiet; }
        ~Quiet() { --m_workspace.m_quiet; }
        Quiet(const Quiet&) = delete;
        Quiet& operator=(const Quiet&) = delete;

      private:
        Workspace& m_workspace;
    };
    /// Called with a block whose shape or text changed (null: all of them), and with a block
    /// that is about to go.
    void setChangeListener(std::function<void(const Block*)> changed, std::function<void(const Block&)> removed)
    {
        m_changed = std::move(changed);
        m_removed = std::move(removed);
    }
    void changed(const Block* block)
    {
        if (m_changed)
            m_changed(block);
    }
    /// Where a block is drawn (from the layout), for blocks that become stacks of their own.
    void setPositionProvider(std::function<Point(const Block&)> provider) { m_positionOf = std::move(provider); }
    Point currentPosition(const Block& block) const;

    FieldProviders& providers() { return m_providers; }
    const FieldProviders& providers() const { return m_providers; }

    /// A new random id like Blockly's.
    std::string newId();
    /// Procedure definitions by name (case-insensitive), except `exclude`.
    bool isProcedureNameUsed(std::string_view name, const Block* exclude) const;
    /// Blockly's Procedures.findLegalName().
    std::string legalProcedureName(std::string_view name, const Block* block) const;

  private:
    friend class Block;
    void addTop(Block& block);
    void removeTop(Block& block);
    Block& createShadow(Connection& connection);

    std::shared_ptr<const Library> m_library;
    std::vector<std::unique_ptr<Block>> m_blocks;
    std::unordered_map<std::string, Block*> m_byId;
    std::vector<Block*> m_topBlocks;
    VariableMap m_variables;
    std::vector<WorkspaceComment> m_comments;
    Json m_unknown = Json::object();
    FieldProviders m_providers;
    History* m_history = nullptr;
    int m_quiet = 0;
    std::function<Point(const Block&)> m_positionOf;
    std::function<void(const Block*)> m_changed;
    std::function<void(const Block&)> m_removed;
    std::uint64_t m_random = 0x9e3779b97f4a7c15ull;
};

/// Blockly's Names.equals(): names that differ only in case are the same.
bool sameName(std::string_view a, std::string_view b);

} // namespace b2op::blocks
