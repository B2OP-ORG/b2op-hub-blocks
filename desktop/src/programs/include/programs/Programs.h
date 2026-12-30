#pragma once

#include "blocks/Codegen.h"
#include "blocks/Library.h"
#include "project/Project.h"

#include "base/Result.h"

#include <memory>
#include <optional>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

// Blocks programs inside a project: what the code generator needs from the project's other
// files, and the content of a blocks file.
namespace b2op::programs
{

/// Every scene of the project's scene files (`.py` starting with `# __scene__:`), by module;
/// files with a broken header are left out (src/scene/project.ts projectScenes()).
std::vector<blocks::SceneInfo> projectScenes(const project::Project& project);
/// Every remote name the project's `.remote` files define, in file order; broken files are
/// left out (src/remote/layout.ts projectSymbols()).
std::vector<blocks::RemoteSymbol> projectSymbols(const project::Project& project);
/// Both, for the generator.
blocks::CodegenContext codegenContext(const project::Project& project);

/// Python module path of a scene file: "scenes/menu.py" → "scenes.menu".
std::string moduleOfPath(std::string_view path);

/// A blocks file for a workspace and its Python: `# __blocks__: <JSON>`, a line break, the
/// Python (as the web app's withBlocksHeader() writes it).
std::string blocksContent(const blocks::Workspace& workspace, std::string_view python);

/// A blocks file's content with its Python made again: loaded as the block editor loads it
/// (older formats upgraded, empty inputs filled), saved with a new header and Python. The
/// same text when nothing changes. Fails for content without a valid blocks header and when
/// the generator fails.
base::Result<std::string> regenerate(std::string_view content, const blocks::CodegenContext& context, std::shared_ptr<const blocks::Library> library);

// ── Renaming scenes and their widgets ─────────────────────────────────────────────────────

/// A file that uses a scene or one of its widgets.
struct SceneUse
{
    std::string path;
    /// A blocks file: its scene and widget fields can be changed with the name.
    bool blocks = false;
    /// How many fields (blocks files) or lines (Python files).
    int count = 0;
    /// Python files: the lines (from 1) and their text.
    std::vector<std::pair<int, std::string>> lines;
};
/// Files other than `exceptPath` that use scene `module`, or only its widget `widget`: blocks
/// files by their scene / widget fields, Python files by lines naming them.
std::vector<SceneUse> findSceneUses(const project::Project& project, std::string_view module, std::optional<std::string_view> widget,
                                    std::string_view exceptPath);
/// A blocks file's content with its scene / widget fields renamed: scene `oldModule` to
/// `newModule` (and every widget field of it), or only widget `oldWidget` to `newWidget`.
/// Only the header changes; the Python is made again with the scenes.
std::string renameSceneRefs(std::string_view content, std::string_view oldModule, std::optional<std::string_view> oldWidget, std::string_view newModule,
                            std::optional<std::string_view> newWidget);

} // namespace b2op::programs
