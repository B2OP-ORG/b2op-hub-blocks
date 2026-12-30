#include "base/ErrorKeys.h"
#include "base/Http.h"
#include "base/Strings.h"

#include <windows.h>
#include <winhttp.h>

#include <fmt/format.h>

#include <atomic>
#include <vector>

namespace b2op::base::detail
{

namespace
{

std::string errorText(DWORD error)
{
    if (error >= WINHTTP_ERROR_BASE && error <= WINHTTP_ERROR_LAST)
    {
        wchar_t* text = nullptr;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_IGNORE_INSERTS, GetModuleHandleW(L"winhttp.dll"),
                       error, 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
        std::string out = text ? std::string(trim(fromWide(text))) : fmt::format("WinHTTP error {}", error);
        LocalFree(text);
        return out;
    }
    return std::system_category().message(static_cast<int>(error));
}

/// Closes once, from whichever thread comes first (a stop closes the request to end a read).
class Handle
{
  public:
    explicit Handle(HINTERNET handle = nullptr) : m_handle(handle) {}
    ~Handle() { close(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void close()
    {
        if (HINTERNET h = m_handle.exchange(nullptr))
            WinHttpCloseHandle(h);
    }
    HINTERNET get() const { return m_handle.load(); }
    explicit operator bool() const { return get() != nullptr; }

  private:
    std::atomic<HINTERNET> m_handle;
};

} // namespace

Result<> platformGet(const HttpRequest& request, const std::function<bool(std::string_view)>& sink, std::stop_token stop,
                     const HttpProgress& progress)
{
    const auto failed = [&](const std::string& what) {
        const DWORD error = GetLastError();
        if (stop.stop_requested())
            return fail(errors::kDownloadCancelled, request.url);
        const std::string text = what + ": " + errorText(error);
        return fail(errors::kDownload, fmt::format("{}: {}", request.url, text), {{"url", request.url}, {"error", errorText(error)}});
    };
    std::wstring url = toWide(request.url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts;
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
        return fail(errors::kNotHttps, request.url, {{"url", request.url}});
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) + std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    // The system's proxy settings (automatic since Windows 8.1, else the configured one).
    HINTERNET opened = WinHttpOpen(L"b2op-hub-editor", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!opened)
        opened = WinHttpOpen(L"b2op-hub-editor", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    Handle session(opened);
    if (!session)
        return failed("WinHttpOpen");
    const int connect = static_cast<int>(request.connectTimeout.count() * 1000);
    const int stall = static_cast<int>(request.stallTimeout.count() * 1000);
    WinHttpSetTimeouts(session.get(), connect, connect, stall, stall);
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(session.get(), WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof decompress);
    Handle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
    if (!connection)
        return failed("WinHttpConnect");
    Handle req(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req)
        return failed("WinHttpOpenRequest");
    // Never from HTTPS to HTTP.
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(req.get(), WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy);
    std::wstring headers;
    for (const auto& [name, value] : request.headers)
        headers += toWide(name + ": " + value + "\r\n");
    // A stop ends a call that waits.
    const std::stop_callback onStop(stop, [&req] { req.close(); });
    if (!WinHttpSendRequest(req.get(), headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : static_cast<DWORD>(-1),
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.get(), nullptr))
        return failed("request");
    DWORD status = 0;
    DWORD size = sizeof status;
    WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                        WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300)
        return fail(errors::kDownloadStatus, fmt::format("{}: HTTP {}", request.url, status), {{"url", request.url}, {"status", std::to_string(status)}});
    std::optional<std::uint64_t> total;
    wchar_t length[32] = {};
    DWORD lengthSize = sizeof length;
    if (WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length, &lengthSize, WINHTTP_NO_HEADER_INDEX))
        total = std::wcstoull(length, nullptr, 10);
    std::uint64_t done = 0;
    std::vector<char> buffer(64 * 1024);
    while (true)
    {
        if (stop.stop_requested())
            return fail(errors::kDownloadCancelled, request.url);
        DWORD read = 0;
        if (!WinHttpReadData(req.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read))
            return failed("read");
        if (read == 0)
            break;
        if (!sink({buffer.data(), read}))
            return fail(errors::kDownloadCancelled, request.url);
        done += read;
        if (progress)
            progress(done, total);
    }
    return {};
}

} // namespace b2op::base::detail
