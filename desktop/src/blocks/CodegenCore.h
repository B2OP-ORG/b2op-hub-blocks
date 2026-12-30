#pragma once

// The machinery of Blockly's CodeGenerator / PythonGenerator (core/generator.ts,
// generators/python/python_generator.ts, core/names.ts), ported for workspaceToPython().
// Private to the blocks module.

#include "blocks/Codegen.h"

#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace b2op::blocks::codegen
{

/// Blockly's Python Order (precedence; smaller binds tighter).
namespace order
{
inline constexpr double atomic = 0;
inline constexpr double collection = 1;
inline constexpr double member = 2.1;
inline constexpr double functionCall = 2.2;
inline constexpr double exponentiation = 3;
inline constexpr double unarySign = 4;
inline constexpr double multiplicative = 5;
inline constexpr double additive = 6;
inline constexpr double relational = 11;
inline constexpr double logicalNot = 12;
inline constexpr double logicalAnd = 13;
inline constexpr double logicalOr = 14;
inline constexpr double conditional = 15;
inline constexpr double none = 99;
} // namespace order

/// What Blockly's generators throw (a block shape they refuse, an unknown type).
struct GeneratorError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

/// A generator function's result: nothing (null), a statement, or a value with its order.
struct Code
{
    enum class Kind
    {
        Null,
        Statement,
        Value,
    };
    Kind kind = Kind::Null;
    std::string text;
    double order = 0;

    static Code null() { return {}; }
    static Code statement(std::string text) { return {Kind::Statement, std::move(text), 0}; }
    static Code value(std::string text, double order) { return {Kind::Value, std::move(text), order}; }
};

/// Blockly's Names: the name database of a generation run.
class Names
{
  public:
    enum class Type
    {
        Variable,
        DeveloperVariable,
        Procedure,
    };

    explicit Names(const std::string& reservedWords);
    void reset();
    void setVariables(const VariableMap* variables) { m_variables = variables; }
    /// The name for a variable id (or a name) or a procedure name, the same every time.
    std::string getName(std::string_view nameOrId, Type type);
    /// A new name not used yet (reserving it).
    std::string getDistinctName(std::string_view name, Type type);

  private:
    std::set<std::string, std::less<>> m_reserved;
    std::map<Type, std::unordered_map<std::string, std::string>> m_db;
    std::set<std::string, std::less<>> m_reverse;
    const VariableMap* m_variables = nullptr;
};

/// Blockly's definitions_ object: keys in the order they first came, a new value for an
/// existing key keeps its place (as JavaScript objects do).
class Definitions
{
  public:
    void set(const std::string& key, std::string value);
    bool has(std::string_view key) const { return m_index.contains(std::string(key)); }
    /// The value; empty for a missing key.
    const std::string& get(std::string_view key) const;
    const std::vector<std::pair<std::string, std::string>>& entries() const { return m_entries; }
    void clear()
    {
        m_entries.clear();
        m_index.clear();
    }

  private:
    std::vector<std::pair<std::string, std::string>> m_entries;
    std::unordered_map<std::string, std::size_t> m_index;
};

class Generator;
using BlockFunction = std::function<Code(const Block&, Generator&)>;

/// Generator functions by block type, in the order the web app registers them (later
/// registrations wrap earlier ones).
const std::unordered_map<std::string, BlockFunction>& blockFunctions();
void registerBlockly(std::unordered_map<std::string, BlockFunction>& table);
void registerProject(std::unordered_map<std::string, BlockFunction>& table);

/// Per-run state of the project's generators (src/blocks/generators/lvgl.ts, remote.ts).
struct RunState
{
    std::unordered_map<std::string, std::string> widgetNames;
    std::unordered_map<std::string, int> widgetCounters;
    /// Remote names declared so far: name → (id, type), in the order they came.
    std::vector<std::pair<std::string, std::pair<int, RemoteType>>> declared;
};

class Generator
{
  public:
    Generator(const Workspace& workspace, const CodegenContext& context, bool marks);

    const Workspace& workspace() const { return m_workspace; }
    const CodegenContext& context() const { return m_context; }
    RunState& run() { return m_run; }

    std::string indent = "    ";
    std::string pass;

    /// Blockly's init(): definitions cleared, names of variables and procedures reserved,
    /// `x = None` lines of the used variables.
    void init();
    /// Blockly's finish(): imports first, then the other definitions, then `code`.
    std::string finish(std::string_view code);

    /// Blockly's blockToCode(): a statement (with the blocks below) or a value.
    Code blockToCode(const Block* block, bool thisOnly = false);
    /// The statement text blockToCode() gives (empty for none).
    std::string statementText(const Block* block);
    /// valueToCode() with the web app's text-input wrapper (str() around non-strings).
    std::string valueToCode(const Block& block, std::string_view input, double outerOrder);
    std::string statementToCode(const Block& block, std::string_view input);
    std::string scrub(const Block& block, std::string code, bool thisOnly = false);
    std::string addLoopTrap(std::string branch, const Block&) { return branch; }
    std::string provideFunction(const std::string& desiredName, std::string_view code);
    std::string getVariableName(std::string_view nameOrId) { return m_names.getName(nameOrId, Names::Type::Variable); }
    std::string getProcedureName(std::string_view name) { return m_names.getName(name, Names::Type::Procedure); }
    Names& names() { return m_names; }
    Definitions& definitions() { return m_definitions; }

    /// FUNCTION_NAME_PLACEHOLDER_.
    static constexpr std::string_view functionNamePlaceholder = "{leCUI8hutHZI4480Dc}";

    /// Variables blocks use, in Blockly's allUsedVarModels() order.
    std::vector<const Variable*> usedVariables() const;
    /// Every block in Blockly's getAllBlocks(false) order (as after loading the workspace).
    std::vector<const Block*> allBlocks() const;

    /// Text markers around a statement's lines (for BlockLines); empty unless marking.
    std::string startMark(const Block& block);
    std::string endMark(const Block& block);
    const std::vector<std::string>& markedIds() const { return m_markedIds; }

  private:
    std::string valueToCodeInner(const Block& block, std::string_view input, double outerOrder);

    const Workspace& m_workspace;
    const CodegenContext& m_context;
    Names m_names;
    Definitions m_definitions;
    std::unordered_map<std::string, std::string> m_functionNames;
    RunState m_run;
    bool m_marks;
    std::vector<std::string> m_markedIds;
    std::unordered_map<const Block*, std::size_t> m_markIndex;
};

// ── Helpers for generator functions ───────────────────────────────────────────────────────

/// The block in an input (null for none or no such input).
const Block* inputTarget(const Block& block, std::string_view input);
/// getFieldValue() as text ("" for no such field).
std::string fieldText(const Block& block, std::string_view name);
/// A number field's value as JavaScript's String() writes it.
std::string fieldNumber(const Block& block, std::string_view name);
/// getVars(): parameter names of a definition or a call.
std::vector<std::string> blockVars(const Block& block);
/// Whether a connection's check only allows strings (outputsString in text.ts).
bool outputsString(const Block* block);
/// The block's comment text (empty for none).
std::string commentText(const Block& block);
/// Blocks below `block` in Blockly's getDescendants(true) order, `block` first.
std::vector<const Block*> descendants(const Block& block);
/// Python string literal like Blockly's text blocks (pyString in remote.ts).
std::string pyString(std::string_view text);
/// A JavaScript number in a string concatenation.
std::string jsNum(double value);

// setup.ts
void needsLpf2(Generator& gen);
void needsTime(Generator& gen);
void needsLvgl(Generator& gen);
void needsLvglImport(Generator& gen);
bool isLvglUsed(Generator& gen);
/// Device handle of a port for a kind ("motor", "color_sensor", …).
std::string registerDevice(Generator& gen, const std::string& port, const std::string& kind);
/// Every device handle name (reserved).
const std::vector<std::string>& deviceVarNames();
/// loops.ts
inline constexpr std::string_view noScreenUpdate = "#@b2op:no-screen-update";
std::vector<std::string> finishLoopBody(std::vector<std::string> body, const std::string& indent, Generator& gen);
std::string stripNoScreenUpdate(std::string_view code);
/// scene.ts
void needsScene(Generator& gen, const std::string& module);
const SceneInfo* findScene(const CodegenContext& context, std::string_view module);
const SceneWidgetInfo* findSceneWidget(const CodegenContext& context, std::string_view module, std::string_view name);
std::pair<std::string, std::string> splitWidgetRef(std::string_view ref);
/// Arguments a scene event handler gets, and lines for the other reporter names.
std::pair<std::string, std::string> eventParams(const std::string* kind, std::string_view body);
/// net.ts
inline constexpr std::string_view netHat = "net_on_message";
const std::vector<std::string>& netHandlerParams();

/// Splits at "\n" (like JavaScript's split("\n")).
std::vector<std::string> splitLines(std::string_view text);
std::string joinLines(const std::vector<std::string>& lines, std::string_view separator = "\n");

} // namespace b2op::blocks::codegen
