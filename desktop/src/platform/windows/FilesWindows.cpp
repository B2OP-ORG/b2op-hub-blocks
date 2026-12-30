#include "AtomicFile.h"
#include "base/Process.h"
#include "base/Strings.h"

#include <windows.h>

#include <cstdio>
#include <io.h>
#include <string>

namespace b2op::base
{

namespace detail
{

std::FILE* openFile(const std::filesystem::path& file, const char* mode)
{
    return _wfopen(file.c_str(), toWide(std::string(mode) + "N").c_str()); // "N": not inherited
}

bool syncFile(std::FILE* file)
{
    return std::fflush(file) == 0 && _commit(_fileno(file)) == 0;
}

void copyPermissions(const std::filesystem::path&, const std::filesystem::path&)
{
    // A new file inherits them from its folder, like the old one did.
}

int currentProcessId()
{
    return static_cast<int>(GetCurrentProcessId());
}

} // namespace detail

bool isProgram(const std::filesystem::path& file)
{
    // Batch files are not programs: they would go through cmd.exe, which interprets the
    // arguments. Not std::filesystem, which cannot look at the Microsoft Store's aliases.
    const std::wstring extension = file.extension().native();
    if (_wcsicmp(extension.c_str(), L".exe") != 0)
        return false;
    const DWORD attributes = GetFileAttributesW(file.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

} // namespace b2op::base
