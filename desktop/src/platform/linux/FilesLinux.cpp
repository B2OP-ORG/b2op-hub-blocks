#include "AtomicFile.h"
#include "base/Process.h"

#include <cerrno>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace b2op::base
{

namespace detail
{

std::FILE* openFile(const std::filesystem::path& file, const char* mode)
{
    return std::fopen(file.c_str(), (std::string(mode) + "e").c_str()); // "e": close on exec
}

bool syncFile(std::FILE* file)
{
    if (std::fflush(file) != 0)
        return false;
    // EINVAL: a file system without support for it
    return fsync(fileno(file)) == 0 || errno == EINVAL;
}

void copyPermissions(const std::filesystem::path& from, const std::filesystem::path& to)
{
    struct stat info{};
    if (stat(from.c_str(), &info) == 0)
        chmod(to.c_str(), info.st_mode & 07777);
}

int currentProcessId()
{
    return getpid();
}

} // namespace detail

bool isProgram(const std::filesystem::path& file)
{
    struct stat info{};
    return stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode) && access(file.c_str(), X_OK) == 0;
}

} // namespace b2op::base
