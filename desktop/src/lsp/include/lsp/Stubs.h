#pragma once

#include "base/Json.h"
#include "base/Result.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// The hub's stubs (src/lsp/stubs/files in the web app, installed as resources/stubs) as the
// language server reads them.
namespace b2op::lsp
{

/// Folders made for ty from the installed stubs, in the cache. ty never lets a search path
/// shadow a module that CPython compiles in (time, math, gc, …), so MicroPython's root-level
/// stubs (typings/*.pyi) go into the custom typeshed's stdlib/, each with a VERSIONS line.
/// The firmware's own stubs (hub, lpf2, machine, …) are the extra search path and win over
/// typeshed for every other module. `environment` is an empty Python installation, so the
/// computer's own packages never show up.
struct StubLayout
{
    std::filesystem::path typeshed;
    std::filesystem::path extra;
    std::filesystem::path environment;
};

/// Builds the layout below `cache` unless an up-to-date one is there. Blocking: not for the
/// main thread.
base::Result<StubLayout> prepareStubs(const std::filesystem::path& stubs, const std::filesystem::path& cache);

/// ty's settings ("configuration") for a project. `overlay`: a folder searched before the
/// stubs, for the project's remote.pyi; empty for none.
base::Json tyConfiguration(const StubLayout& layout, const std::filesystem::path& overlay = {});

/// A control of the project's remote controller, as `remote.<name>`.
struct RemoteControl
{
    std::string name;
    std::string pythonType; ///< int, float, bool, str
    /// For the docstring: what it is ("Slider"), its id, the file it is in.
    std::string kind;
    int id = 0;
    std::string file;
};
/// Whether `remote.<name>` can read the control: an identifier, not private, not a keyword and
/// not a name the module defines itself.
bool isRemoteAttributeName(std::string_view name);
/// The firmware's remote.pyi with one typed attribute per control (src/remote/stub.ts).
std::string remoteStubText(std::string_view base, const std::vector<RemoteControl>& controls);

} // namespace b2op::lsp
