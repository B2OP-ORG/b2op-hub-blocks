#pragma once

#include "blocks/Model.h"

#include "base/Result.h"

#include <optional>
#include <string>
#include <vector>

// Python from blocks: a port of the web app's workspaceToPython() (src/codegen/pythonGen.ts),
// the project's block generators (src/blocks/generators/) and Blockly's own Python generator.
// The output must be byte for byte the web app's: golden files exported from it check this
// (tests/data/golden/codegen/).
namespace b2op::blocks
{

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

/// What the generator knows from outside the workspace.
struct CodegenContext
{
    std::vector<SceneInfo> scenes;
    std::vector<RemoteSymbol> remotes;
    /// Scene module names user variables must not take. Nothing: the first part of each
    /// scene's module. (The web app keeps the ones of its first generation, which the golden
    /// files record.)
    std::optional<std::vector<std::string>> reservedModules;
    bool operator==(const CodegenContext&) const = default;
};

/// Lines of the generated Python that a statement block (with the blocks inside it) wrote.
struct BlockLines
{
    std::string blockId;
    /// 0-based, both included.
    int first = 0;
    int last = 0;
};

struct GeneratedPython
{
    std::string code;
    /// Statement blocks and hats with their lines, outer blocks first; empty when not asked
    /// for or when they could not be found.
    std::vector<BlockLines> lines;
};

/// The Python of a blocks program: hats, functions and the main program, with the imports
/// and helpers they need. An empty workspace gives "". Fails on blocks it has no generator
/// for (types this program doesn't know) and on shapes Blockly's generators refuse.
base::Result<GeneratedPython> workspaceToPython(const Workspace& workspace, const CodegenContext& context, bool withLines = false);

} // namespace b2op::blocks
