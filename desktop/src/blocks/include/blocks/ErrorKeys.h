#pragma once

// Translation keys of the errors this module reports. Every key here needs an entry in the
// translation catalogs.
namespace b2op::blocks::errors
{

inline constexpr const char* kBlockData = "desktop.errors.blockData";           // the program's own block data is damaged
inline constexpr const char* kBlocksDamaged = "desktop.errors.blocksDamaged";   // a file's blocks can't be read at all
inline constexpr const char* kCodegenFailed = "desktop.errors.codegenFailed";   // {{error}}: no Python from the blocks

} // namespace b2op::blocks::errors
