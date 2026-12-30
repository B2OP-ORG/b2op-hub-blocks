#include "TestSupport.h"

#include "base/Files.h"
#include "base/Paths.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <random>
#include <stdexcept>
#include <system_error>

namespace b2op::test
{

namespace fs = std::filesystem;

TemporaryDirectory::TemporaryDirectory()
{
    std::random_device random;
    m_path = fs::temp_directory_path() / base::pathFromUtf8(fmt::format("b2op teszt árvíztűrő {:08x}", random()));
    fs::create_directories(m_path);
}

TemporaryDirectory::~TemporaryDirectory()
{
    std::error_code ignored;
    fs::remove_all(m_path, ignored);
}

fs::path helperProgram()
{
    return programFile(base::locatePaths().value().executable.parent_path(), "b2op_test_helper");
}

fs::path programFile(const fs::path& directory, std::string_view name)
{
    fs::path file = directory / base::pathFromUtf8(name);
#ifdef _WIN32
    file += L".exe";
#endif
    return file;
}

fs::path makeFakeProgram(const fs::path& directory, std::string_view name, std::string_view output, int exitCode)
{
    const fs::path program = programFile(directory, name);
    fs::create_directories(directory);
    fs::copy_file(helperProgram(), program, fs::copy_options::overwrite_existing);
    fs::path script = program;
    script += ".fake";
    if (!base::writeFile(script, fmt::format("{}\n{}", exitCode, output)))
        throw std::runtime_error("cannot write the fake program's script");
    return program;
}

base::Environment environmentWithPath(std::initializer_list<fs::path> directories)
{
#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    std::string path;
    for (const fs::path& directory : directories)
    {
        if (!path.empty())
            path += separator;
        path += base::pathToUtf8(directory);
    }
    base::Environment environment = base::Environment::current();
    environment.set("PATH", path);
    return environment;
}

} // namespace b2op::test
