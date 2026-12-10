#include "base/Paths.h"

#include "base/BuildInfo.h"
#include "base/ErrorKeys.h"

#include <windows.h>

#include <knownfolders.h>
#include <shlobj.h>
#include <string>
#include <system_error>

namespace b2op::base
{

namespace fs = std::filesystem;

namespace
{

Result<fs::path> knownFolder(REFKNOWNFOLDERID id, const char* name)
{
    wchar_t* folder = nullptr;
    const HRESULT result = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &folder);
    if (FAILED(result))
    {
        CoTaskMemFree(folder);
        return fail(errors::kDirectories,
                    std::string(name) + ": " + std::system_category().message(static_cast<int>(result)));
    }
    fs::path path(folder);
    CoTaskMemFree(folder);
    return path;
}

} // namespace

Result<Paths> locatePaths()
{
    std::wstring file(MAX_PATH, L'\0');
    while (true)
    {
        const DWORD size = GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size()));
        if (size == 0)
            return fail(errors::kDirectories, std::system_category().message(static_cast<int>(GetLastError())));
        if (size < file.size())
        {
            file.resize(size);
            break;
        }
        file.resize(file.size() * 2);
    }
    return locatePaths(fs::path(file), Environment::current());
}

Result<Paths> locatePaths(const fs::path& executable, const Environment&)
{
    const Result<fs::path> roaming = knownFolder(FOLDERID_RoamingAppData, "AppData");
    const Result<fs::path> local = knownFolder(FOLDERID_LocalAppData, "Local AppData");
    const Result<fs::path> documents = knownFolder(FOLDERID_Documents, "Documents");
    for (const Result<fs::path>* folder : {&roaming, &local, &documents})
    {
        if (!*folder)
            return fail(folder->error());
    }

    Paths paths;
    paths.executable = executable;
    paths.config = *roaming / kAppId;
    paths.data = *local / kAppId / L"data";
    paths.state = *local / kAppId / L"state";
    paths.cache = *local / kAppId / L"cache";
    paths.documents = *documents;

    std::error_code error;
    const fs::path program = executable.parent_path();
    if (fs::exists(program / L"resources" / L"generated" / L"version.json", error))
        paths.resources = program / L"resources";
    if (fs::is_directory(program / L"tools", error))
        paths.tools = program / L"tools";
    return paths;
}

} // namespace b2op::base
