#include "firmware/Store.h"

#include "base/Files.h"
#include "base/Json.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "firmware/ErrorKeys.h"

#include <cctype>

namespace b2op::firmware
{

namespace fs = std::filesystem;
using base::Json;

namespace
{

std::string slugOf(const Entry& entry)
{
    if (!entry.folder.empty() && entry.folder.find_first_of("/\\.") == std::string::npos)
        return entry.folder;
    std::string out;
    for (const char c : entry.board + "_" + entry.revision)
        out.push_back(std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '_');
    return out;
}

std::string safeVersion(std::string_view version)
{
    std::string out;
    for (const char c : version)
        out.push_back(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' ? c : '_');
    return out;
}

/// Manifest and parts of a folder, when everything is there and fits.
base::Result<LocalFirmware> fromFiles(const fs::path& folder, std::string_view url)
{
    const base::Result<Json> json = base::readJsonFile(folder / "manifest.json");
    if (!json)
        return base::fail(json.error());
    base::Result<Manifest> manifest = parseManifest(*json, url);
    if (!manifest)
        return base::fail(manifest.error());
    LocalFirmware local;
    local.manifest = std::move(*manifest);
    local.offline = true;
    for (const Part& part : local.manifest.parts)
    {
        const fs::path file = folder / base::pathFromUtf8(part.path);
        if (base::Result<> ok = checkPart(part, file); !ok)
            return base::fail(ok.error());
        local.files.push_back(file);
    }
    local.verified = local.manifest.verifiable();
    return local;
}

} // namespace

base::Result<> checkPart(const Part& part, const fs::path& file)
{
    const base::Result<std::string> bytes = base::readFile(file);
    if (!bytes)
        return base::fail(bytes.error());
    const std::string name = base::pathToUtf8(file.filename());
    if (part.size && bytes->size() != *part.size)
        return base::fail(errors::kSize, name + ": " + std::to_string(bytes->size()) + " bytes", {{"file", name}});
    std::string expected = part.sha256.value_or("");
    for (char& c : expected)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (part.sha256 && base::sha256Hex(*bytes) != expected)
        return base::fail(errors::kChecksum, name, {{"file", name}});
    return {};
}

fs::path Store::folderOf(const Entry& entry, const std::string& version) const
{
    return m_cache / "firmware" / slugOf(entry) / safeVersion(version);
}

base::Result<Catalog> Store::catalog(const std::string& url, std::stop_token stop, bool* fromCache) const
{
    if (fromCache)
        *fromCache = false;
    const fs::path kept = m_cache / "firmware" / "catalog.json";
    base::Result<std::string> body = base::httpGet({.url = url}, std::move(stop));
    if (body)
    {
        const Json json = Json::parse(*body, nullptr, false);
        if (json.is_discarded() || !json.is_object())
            return base::fail(errors::kBadCatalog, url, {{"url", url}});
        (void)base::writeFile(kept, *body);
        return Catalog::parse(json, url);
    }
    // Offline: the one from last time.
    if (const base::Result<Json> old = base::readJsonFile(kept); old && old->is_object())
    {
        if (fromCache)
            *fromCache = true;
        return Catalog::parse(*old, url);
    }
    return base::fail(std::move(body.error()));
}

base::Result<LocalFirmware> Store::fetch(const Entry& entry, const std::string& version, std::stop_token stop, const base::HttpProgress& progress) const
{
    const std::string url = entry.manifestOf(version);
    if (url.empty())
        return base::fail(errors::kBadManifest, entry.board + " " + version, {{"url", entry.board + " " + version}});
    const fs::path folder = folderOf(entry, version);
    base::Result<std::string> body = base::httpGet({.url = url}, stop);
    if (!body)
    {
        // Offline: from the cache, if all of it is there.
        if (base::Result<LocalFirmware> cached = fromFiles(folder, url))
            return cached;
        return base::fail(std::move(body.error()));
    }
    const Json json = Json::parse(*body, nullptr, false);
    base::Result<Manifest> manifest = parseManifest(json, url);
    if (!manifest)
        return base::fail(manifest.error());
    std::uint64_t total = 0;
    bool totalKnown = true;
    for (const Part& p : manifest->parts)
    {
        if (p.size)
            total += *p.size;
        else
            totalKnown = false;
    }
    LocalFirmware local;
    local.manifest = *manifest;
    local.offline = true;
    std::uint64_t before = 0;
    for (const Part& part : manifest->parts)
    {
        const fs::path file = folder / base::pathFromUtf8(part.path);
        // Kept from last time: only when it matches what the manifest says now.
        std::error_code ec;
        const bool kept = fs::exists(file, ec) && (part.sha256 || part.size) && checkPart(part, file).has_value();
        if (!kept)
        {
            local.offline = false;
            const auto progressOf = [&](std::uint64_t done, std::optional<std::uint64_t>) {
                if (progress)
                    progress(before + done, totalKnown ? std::optional(total) : std::nullopt);
            };
            if (base::Result<> got = base::httpDownload({.url = part.url}, file, stop, progressOf); !got)
                return base::fail(std::move(got.error()));
            if (base::Result<> ok = checkPart(part, file); !ok)
            {
                fs::remove(file, ec);
                return base::fail(ok.error());
            }
        }
        before += fs::file_size(file, ec);
        local.files.push_back(file);
    }
    (void)base::writeFile(folder / "manifest.json", *body);
    local.verified = manifest->verifiable();
    return local;
}

base::Result<LocalFirmware> Store::fromFolder(const fs::path& folder)
{
    return fromFiles(folder, base::fileUrl(folder / "manifest.json"));
}

} // namespace b2op::firmware
