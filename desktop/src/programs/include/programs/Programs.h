#pragma once

#include "blocks/Codegen.h"
#include "blocks/Library.h"
#include "project/Project.h"

#include "base/Result.h"

#include <memory>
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

} // namespace b2op::programs
