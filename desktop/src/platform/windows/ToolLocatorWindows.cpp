#include "ToolLocatorPlatform.h"

#include "base/Process.h"
#include "base/Strings.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <string>

namespace b2op::base::detail
{

namespace fs = std::filesystem;

namespace
{

std::wstring registryText(HKEY root, const std::wstring& key, const wchar_t* name)
{
    DWORD size = 0;
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size == 0)
        return {};
    std::wstring text(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, text.data(), &size) != ERROR_SUCCESS)
        return {};
    text.resize(size / sizeof(wchar_t) - 1); // without the final zero
    return text;
}

/// Installations from python.org, registered as described in PEP 514, newest first.
std::vector<fs::path> registeredPythons()
{
    std::vector<std::pair<Version, fs::path>> found;
    for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
    {
        const std::wstring core = L"SOFTWARE\\Python\\PythonCore";
        HKEY key = nullptr;
        if (RegOpenKeyExW(root, core.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
            continue;
        for (DWORD index = 0;; ++index)
        {
            wchar_t name[256];
            DWORD size = static_cast<DWORD>(std::size(name));
            if (RegEnumKeyExW(key, index, name, &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                break;
            const std::wstring install = core + L"\\" + name + L"\\InstallPath";
            fs::path program = registryText(root, install, L"ExecutablePath");
            if (program.empty())
            {
                const std::wstring directory = registryText(root, install, nullptr);
                if (directory.empty())
                    continue;
                program = fs::path(directory) / L"python.exe";
            }
            found.emplace_back(Version::find(fromWide(name)).value_or(Version{}), std::move(program));
        }
        RegCloseKey(key);
    }
    std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return a.first > b.first; });

    std::vector<fs::path> programs;
    for (auto& [version, program] : found)
        programs.push_back(std::move(program));
    return programs;
}

/// The launcher py.exe knows all installed versions; ask which one it would use.
std::vector<fs::path> launcherPython(const Environment& environment)
{
    std::vector<fs::path> launchers = findPrograms("py", environment);
    if (const std::optional<std::string> windows = environment.get("SystemRoot"))
        launchers.push_back(pathFromUtf8(*windows) / L"py.exe");
    for (const fs::path& launcher : launchers)
    {
        if (!isProgram(launcher))
            continue;
        ProcessOptions options;
        options.program = launcher;
        options.arguments = {"-3", "-X", "utf8", "-c", "import sys; print(sys.executable)"};
        options.environment = environment;
        const Result<ProcessOutput> output = runProcess(std::move(options), std::chrono::seconds(20));
        if (output && output->exitCode == 0)
            return {pathFromUtf8(trim(output->output))};
    }
    return {};
}

std::vector<fs::path> pythons(const Environment& environment)
{
    std::vector<fs::path> programs = launcherPython(environment);
    const std::vector<fs::path> registered = registeredPythons();
    programs.insert(programs.end(), registered.begin(), registered.end());
    return programs;
}

} // namespace

std::vector<fs::path> wellKnownPrograms(Tool tool, const Environment& environment)
{
    if (tool == Tool::Python)
        return pythons(environment);

    const fs::path file = pathFromUtf8(std::string(toolName(tool)) + ".exe");
    std::vector<fs::path> programs;
    // pipx and uv install here.
    if (const std::optional<std::string> profile = environment.get("USERPROFILE"))
        programs.push_back(pathFromUtf8(*profile) / L".local" / L"bin" / file);
    // pip puts programs next to its Python, in a folder that is usually not in the PATH.
    for (const fs::path& python : pythons(environment))
        programs.push_back(python.parent_path() / L"Scripts" / file);
    return programs;
}

bool isStoreAlias(const fs::path& program)
{
    const fs::path directory = program.parent_path();
    return _wcsicmp(directory.filename().c_str(), L"WindowsApps") == 0 &&
           _wcsicmp(directory.parent_path().filename().c_str(), L"Microsoft") == 0;
}

} // namespace b2op::base::detail
