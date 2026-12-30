#include "base/ErrorKeys.h"
#include "base/Http.h"

#include <curl/curl.h>

#include <fmt/format.h>

#include <mutex>

namespace b2op::base::detail
{

namespace
{

struct Transfer
{
    CURL* curl;
    const std::function<bool(std::string_view)>* sink;
    const HttpProgress* progress;
    std::stop_token stop;
    bool sinkFailed = false;
};

std::size_t write(char* data, std::size_t size, std::size_t count, void* user)
{
    auto& t = *static_cast<Transfer*>(user);
    // An error page is no content.
    long status = 0;
    curl_easy_getinfo(t.curl, CURLINFO_RESPONSE_CODE, &status);
    if (status != 0 && (status < 200 || status >= 300))
        return size * count;
    if (!(*t.sink)({data, size * count}))
    {
        t.sinkFailed = true;
        return 0;
    }
    return size * count;
}

int progressOf(void* user, curl_off_t total, curl_off_t done, curl_off_t, curl_off_t)
{
    auto& t = *static_cast<Transfer*>(user);
    if (t.stop.stop_requested())
        return 1;
    if (*t.progress && done > 0)
        (*t.progress)(static_cast<std::uint64_t>(done), total > 0 ? std::optional(static_cast<std::uint64_t>(total)) : std::nullopt);
    return 0;
}

void initialise()
{
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

} // namespace

Result<> platformGet(const HttpRequest& request, const std::function<bool(std::string_view)>& sink, std::stop_token stop,
                     const HttpProgress& progress)
{
    initialise();
    CURL* curl = curl_easy_init();
    if (!curl)
        return fail(errors::kDownload, "curl_easy_init", {{"url", request.url}, {"error", "curl"}});
    Transfer transfer{curl, &sink, &progress, std::move(stop)};
    curl_slist* headers = nullptr;
    for (const auto& [name, value] : request.headers)
        headers = curl_slist_append(headers, (name + ": " + value).c_str());
    char message[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str());
    // HTTPS only, also after redirects; the certificate is checked (curl's default, kept on).
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(request.connectTimeout.count()));
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, static_cast<long>(request.stallTimeout.count()));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressOf);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 0L);
    const CURLcode code = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (code == CURLE_ABORTED_BY_CALLBACK || transfer.stop.stop_requested())
        return fail(errors::kDownloadCancelled, request.url);
    if (code != CURLE_OK)
    {
        const std::string text = message[0] ? message : curl_easy_strerror(code);
        return fail(errors::kDownload, fmt::format("{}: {}", request.url, text), {{"url", request.url}, {"error", text}});
    }
    if (status < 200 || status >= 300)
        return fail(errors::kDownloadStatus, fmt::format("{}: HTTP {}", request.url, status), {{"url", request.url}, {"status", std::to_string(status)}});
    return {};
}

} // namespace b2op::base::detail
