#pragma once

#include "blocks/Library.h"

#include "base/Json.h"

#include <filesystem>
#include <memory>
#include <string>

namespace b2op::blocks::test
{

/// The exported block data in the source tree.
inline std::filesystem::path dataDir()
{
    return std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "blocks";
}

/// The library in a language, loaded once.
std::shared_ptr<const Library> library(const std::string& language = "en");

base::Json readSample(const std::string& name);

} // namespace b2op::blocks::test
