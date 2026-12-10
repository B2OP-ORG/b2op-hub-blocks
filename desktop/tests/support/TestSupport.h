#pragma once

#include "base/Environment.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace b2op::test
{

/// A folder that disappears with the object. Its name has spaces and accented characters:
/// what works here works in the home directory of a Hungarian user.
class TemporaryDirectory
{
  public:
    TemporaryDirectory();
    ~TemporaryDirectory();
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    const std::filesystem::path& path() const { return m_path; }

  private:
    std::filesystem::path m_path;
};

/// tests/helper/helper.cpp, compiled.
std::filesystem::path helperProgram();

/// "name" on Linux, "name.exe" on Windows.
std::filesystem::path programFile(const std::filesystem::path& directory, std::string_view name);

/// Puts a program into a folder that prints `output` and ends with `exitCode`, whatever it is
/// asked.
std::filesystem::path makeFakeProgram(const std::filesystem::path& directory, std::string_view name,
                                      std::string_view output, int exitCode = 0);

/// The environment of this process, but with only these folders in the PATH.
base::Environment environmentWithPath(std::initializer_list<std::filesystem::path> directories);

} // namespace b2op::test
