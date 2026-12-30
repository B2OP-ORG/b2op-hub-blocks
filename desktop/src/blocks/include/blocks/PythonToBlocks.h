#pragma once

#include "blocks/Codegen.h"
#include "blocks/Library.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

// Python → blocks: a port of the web app's src/codegen/pythonToBlocks/ and
// src/codegen/translate.ts. Python is parsed; statements and expressions are matched against
// templates made from the block generators themselves (each block type generated with
// placeholders in its inputs), while control flow, hats, functions, literals and variables are
// built directly. Anything without a block stays as written in a raw Python block. The result
// must equal the web app's: golden files check it (tests/data/golden/codegen/toBlocks*.json).
namespace b2op::blocks
{

/// The patterns of every block type for one context (scenes and remote names shape some of
/// them). Building takes a moment: keep it while the context stays (see templatesFor()).
class TemplateSet;

/// Templates for a library (English is used whatever its language) and a context; built
/// once per context and kept. Safe to call from any thread.
std::shared_ptr<const TemplateSet> templatesFor(const std::shared_ptr<const Library>& library, const CodegenContext& context);

struct PythonTranslation
{
    /// Blockly workspace JSON, as the web app's translationToWorkspace() writes it.
    Json workspace;
    /// Some code is kept in raw Python blocks.
    bool hasRaw = false;
};

/// Blocks for Python (a blocks header in it is ignored).
PythonTranslation pythonToBlocks(std::string_view source, const CodegenContext& context, const std::shared_ptr<const Library>& library);

/// The Python of workspace JSON (older formats upgraded), as the web app's generate().
base::Result<std::string> pythonOfWorkspace(const Json& workspace, const CodegenContext& context, const std::shared_ptr<const Library>& library);

/// Python → blocks with the check whether the blocks give the same program back.
struct TranslationCheck
{
    bool hasRaw = false;
    /// The Python of the blocks is the same program as the source.
    bool roundTripOk = false;
    Json workspace;
    std::string regen;
};
TranslationCheck checkTranslation(std::string_view source, const CodegenContext& context, const std::shared_ptr<const Library>& library);

/// The same program written twice: equal text, or equal structure (parentheses, quoting,
/// spacing and import order don't count; comments do). `a` may declare more variables
/// (`x = None`) but keeps every declaration of `b`.
bool samePython(std::string_view a, std::string_view b);
/// `regen` does what `source` does: like samePython(), but `regen` may also import more and
/// hold what the generator writes by itself (device handles, helper functions).
bool sameProgram(std::string_view regen, std::string_view source, const TemplateSet& templates);

/// Python with "\r\n" made "\n", old version tags and trailing spaces gone, runs of blank
/// lines as one, trimmed (the web app's normalizePython()).
std::string normalizePython(std::string_view source);

} // namespace b2op::blocks
