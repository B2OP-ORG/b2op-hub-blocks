#pragma once

#include "base/Result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Downloads: HTTPS only, the certificate is always checked, the system's proxy is used. libcurl on
// Linux, WinHTTP on Windows. file:// addresses read local files (a folder the user chose, tests).
// Everything here blocks: call it on a thread of its own.
namespace b2op::base
{

struct HttpRequest
{
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::chrono::seconds connectTimeout{15};
    /// A transfer that moves nothing for this long ends with an error.
    std::chrono::seconds stallTimeout{30};
};

/// Bytes so far, and of the whole when the server said.
using HttpProgress = std::function<void(std::uint64_t done, std::optional<std::uint64_t> total)>;

/// The body of a GET. A status other than 2xx is an error (desktop.errors.downloadStatus).
Result<std::string> httpGet(const HttpRequest& request, std::stop_token stop = {}, const HttpProgress& progress = {});
/// The same into a file: written beside it and renamed once complete.
Result<> httpDownload(const HttpRequest& request, const std::filesystem::path& file, std::stop_token stop = {},
                      const HttpProgress& progress = {});
/// `relative` against `base`, as a browser does: absolute addresses stay, others replace the
/// last part of `base`'s path.
std::string resolveUrl(std::string_view base, std::string_view relative);
/// file:// address of a local file.
std::string fileUrl(const std::filesystem::path& file);

namespace detail
{
/// The system's part: https only. `sink` gets the body in pieces; false ends the transfer.
Result<> platformGet(const HttpRequest& request, const std::function<bool(std::string_view)>& sink, std::stop_token stop,
                     const HttpProgress& progress);
} // namespace detail

} // namespace b2op::base
