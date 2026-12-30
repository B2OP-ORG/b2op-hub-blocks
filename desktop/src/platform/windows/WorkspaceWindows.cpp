#include "WorkspacePlatform.h"

#include "base/Strings.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <fmt/format.h>

#ifdef __GNUC__
// COM interfaces have no virtual destructor; the sink is never deleted through one.
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif

namespace b2op::project::detail
{

namespace fs = std::filesystem;

namespace
{

template <class T>
struct ComPointer
{
    ComPointer() = default;
    ComPointer(const ComPointer&) = delete;
    ComPointer& operator=(const ComPointer&) = delete;
    ~ComPointer()
    {
        if (pointer)
            pointer->Release();
    }
    T* operator->() const { return pointer; }
    void** out() { return reinterpret_cast<void**>(&pointer); }
    T* pointer = nullptr;
};

struct ComScope
{
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~ComScope()
    {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};

/// Learns where the item went, and stops a deletion that would not go to the recycle bin. Lives
/// on the stack of trash(): references are not counted.
class DeleteSink final : public IFileOperationProgressSink
{
  public:
    std::wstring stored;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override
    {
        if (!IsEqualIID(id, __uuidof(IUnknown)) && !IsEqualIID(id, __uuidof(IFileOperationProgressSink)))
        {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = this;
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem*) override
    {
        return (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) ? S_OK : E_ABORT;
    }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem* created) override
    {
        PWSTR name = nullptr;
        if (created && SUCCEEDED(created->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name)
        {
            stored = name;
            CoTaskMemFree(name);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
};

} // namespace

std::expected<TrashItem, std::string> trash(const fs::path& target)
{
    const auto failed = [](const char* what, HRESULT result) {
        return std::unexpected(fmt::format("{} failed with {:#x}", what, static_cast<unsigned long>(result)));
    };
    std::error_code error;
    // No "\\?\" prefix, which the shell does not take.
    const std::wstring from = fs::absolute(target, error).lexically_normal().make_preferred().wstring();
    const ComScope com;
    ComPointer<IFileOperation> operation;
    if (const HRESULT r = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, __uuidof(IFileOperation), operation.out()); FAILED(r))
        return failed("IFileOperation", r);
    ComPointer<IShellItem> item;
    if (const HRESULT r = SHCreateItemFromParsingName(from.c_str(), nullptr, __uuidof(IShellItem), item.out()); FAILED(r))
        return failed("SHCreateItemFromParsingName", r);
    DeleteSink sink;
    if (const HRESULT r = operation->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI); FAILED(r))
        return failed("SetOperationFlags", r);
    if (const HRESULT r = operation->DeleteItem(item.pointer, &sink); FAILED(r))
        return failed("DeleteItem", r);
    if (const HRESULT r = operation->PerformOperations(); FAILED(r))
        return failed("PerformOperations", r);
    BOOL aborted = FALSE;
    if (SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && aborted)
        return std::unexpected("not possible with the recycle bin");
    // The bin keeps "$R123.py" with a note "$I123.py" about it.
    TrashItem result{sink.stored, {}};
    if (std::wstring name = result.stored.filename().wstring(); name.starts_with(L"$R"))
    {
        name[1] = L'I';
        result.info = result.stored.parent_path() / name;
    }
    return result;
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
