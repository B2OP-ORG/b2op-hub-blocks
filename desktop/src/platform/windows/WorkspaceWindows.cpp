#include "WorkspacePlatform.h"

#include "base/Strings.h"

#include <windows.h>
#include <shellapi.h>

#include <fmt/format.h>

namespace b2op::project::detail
{

namespace fs = std::filesystem;

std::expected<void, std::string> trash(const fs::path& target)
{
    std::error_code error;
    // Double zero at the end; no "\\?\" prefix, which the shell does not take.
    std::wstring from = fs::absolute(target, error).lexically_normal().wstring();
    from.push_back(L'\0');
    from.push_back(L'\0');
    SHFILEOPSTRUCTW operation{};
    operation.wFunc = FO_DELETE;
    operation.pFrom = from.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_WANTNUKEWARNING;
    const int result = SHFileOperationW(&operation);
    if (result != 0)
        return std::unexpected(fmt::format("SHFileOperation failed with {:#x}", result));
    if (operation.fAnyOperationsAborted)
        return std::unexpected("cancelled");
    return {};
}

namespace
{

class WindowsLock final : public ProjectLock
{
  public:
    explicit WindowsLock(HANDLE file) : m_file(file) {}
    ~WindowsLock() override
    {
        if (m_file != INVALID_HANDLE_VALUE)
            CloseHandle(m_file);
    }

  private:
    HANDLE m_file;
};

} // namespace

std::unique_ptr<ProjectLock> lockFile(const fs::path& path, const std::string& key)
{
    // Nobody else may open it while we hold it; it goes when the last handle closes, also
    // when the program crashes.
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED)
            return nullptr;
        return std::make_unique<WindowsLock>(INVALID_HANDLE_VALUE); // no lock files possible
    }
    const std::string text = fmt::format("{}\r\n{}\r\n", GetCurrentProcessId(), key);
    DWORD written = 0;
    WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    return std::make_unique<WindowsLock>(file);
}

} // namespace b2op::project::detail
