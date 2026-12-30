#pragma once

#include <cstdio>
#include <filesystem>

// System-specific part of Files.cpp and Log.cpp.
namespace b2op::base::detail
{

/// fopen() for any path. The file is not inherited by programs we start.
std::FILE* openFile(const std::filesystem::path& file, const char* mode);
/// Waits until the content is on the disk.
bool syncFile(std::FILE* file);
/// Gives `to` the permissions of `from`, where the system has such a thing.
void copyPermissions(const std::filesystem::path& from, const std::filesystem::path& to);
int currentProcessId();

} // namespace b2op::base::detail
