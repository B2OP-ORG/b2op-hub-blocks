#pragma once

#include "scene/Model.h"

#include <string>
#include <string_view>

// The Python module a scene becomes (a port of src/scene/codegen.ts). It must be byte-identical
// to the web app's: the golden files in tests/data/golden/scenes.json check it.
namespace b2op::scene
{

/// The generated module, without the header line. Kinds this version doesn't know are left out.
std::string sceneToPython(const SceneDoc& doc, std::string_view moduleName);

} // namespace b2op::scene
