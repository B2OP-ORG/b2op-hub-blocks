#include "base/Http.h"

#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <cctype>
#include <fstream>

namespace b2op::base
{

namespace
{

bool startsWithNoCase(std::string_view text, std::string_view prefix)
{
    if (text.size() < prefix.size())
        return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(text[i])) != prefix[i])
            return false;
    return true;
}

int hexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/// The local path of a file:// address.
std::filesystem::path filePath(std::string_view url)
{
    std::string_view rest = url.substr(7); // file://
    if (rest.starts_with("localhost/"))
        rest.remove_prefix(9);
    std::string decoded;
    for (std::size_t i = 0; i < rest.size(); ++i)
    {
        if (rest[i] == '%' && i + 2 < rest.size() && hexValue(rest[i + 1]) >= 0 && hexValue(rest[i + 2]) >= 0)
        {
            decoded.push_back(static_cast<char>(hexValue(rest[i + 1]) * 16 + hexValue(rest[i + 2])));
            i += 2;
        }
        else
            decoded.push_back(rest[i]);
    }
#ifdef _WIN32
    // file:///C:/folder
    if (decoded.size() > 2 && decoded[0] == '/' && decoded[2] == ':')
        decoded.erase(0, 1);
#endif
    return pathFromUtf8(decoded);
}

Result<> get(const HttpRequest& request, const std::function<bool(std::string_view)>& sink, std::stop_token stop, const HttpProgress& progress)
{
    if (startsWithNoCase(request.url, "file://"))
    {
        const std::filesystem::path path = filePath(request.url);
        Result<std::string> content = readFile(path);
        if (!content)
            return fail(errors::kDownload, content.error().detail, {{"url", request.url}, {"error", content.error().detail}});
        if (progress)
            progress(content->size(), content->size());
        sink(*content);
        return {};
    }
    if (!startsWithNoCase(request.url, "https://"))
        return fail(errors::kNotHttps, request.url, {{"url", request.url}});
    return detail::platformGet(request, sink, std::move(stop), progress);
}

} // namespace

Result<std::string> httpGet(const HttpRequest& request, std::stop_token stop, const HttpProgress& progress)
{
    std::string body;
    if (Result<> got = get(
            request,
            [&](std::string_view piece) {
                body += piece;
                return true;
            },
            std::move(stop), progress);
        !got)
        return fail(std::move(got.error()));
    return body;
}

Result<> httpDownload(const HttpRequest& request, const std::filesystem::path& file, std::stop_token stop, const HttpProgress& progress)
{
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::filesystem::path partial = file;
    partial += ".part";
    std::ofstream out(partial, std::ios::binary | std::ios::trunc);
    if (!out)
        return fail(errors::kFileWrite, pathToUtf8(partial), {{"file", pathToUtf8(partial)}});
    bool written = true;
    Result<> got = get(
        request,
        [&](std::string_view piece) {
            out.write(piece.data(), static_cast<std::streamsize>(piece.size()));
            written = static_cast<bool>(out);
            return written;
        },
        std::move(stop), progress);
    out.close();
    if (!got || !written || !out)
    {
        std::filesystem::remove(partial, ec);
        if (!got)
            return got;
        return fail(errors::kFileWrite, pathToUtf8(file), {{"file", pathToUtf8(file)}});
    }
    std::filesystem::rename(partial, file, ec);
    if (ec)
    {
        std::filesystem::remove(partial, ec);
        return fail(errors::kFileWrite, pathToUtf8(file) + ": " + ec.message(), {{"file", pathToUtf8(file)}});
    }
    return {};
}

std::string resolveUrl(std::string_view base, std::string_view relative)
{
    const std::size_t scheme = relative.find("://");
    if (scheme != std::string_view::npos && relative.find('/') > scheme)
        return std::string(relative);
    const std::size_t baseScheme = base.find("://");
    const std::size_t pathStart = baseScheme == std::string_view::npos ? 0 : base.find('/', baseScheme + 3);
    if (relative.starts_with('/'))
        return std::string(base.substr(0, pathStart == std::string_view::npos ? base.size() : pathStart)) + std::string(relative);
    const std::size_t query = base.find_first_of("?#");
    const std::string_view path = base.substr(0, query);
    const std::size_t slash = path.rfind('/');
    return std::string(path.substr(0, slash == std::string_view::npos ? 0 : slash + 1)) + std::string(relative);
}

std::string fileUrl(const std::filesystem::path& file)
{
    std::string path = pathToUtf8(std::filesystem::absolute(file));
#ifdef _WIN32
    for (char& c : path)
        if (c == '\\')
            c = '/';
    path = "/" + path;
#endif
    std::string out = "file://";
    for (const char c : path)
    {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || u >= 0x80 || std::string_view("/-._~:").find(c) != std::string_view::npos)
            out.push_back(c);
        else
            out += fmt::format("%{:02X}", u);
    }
    return out;
}

} // namespace b2op::base
