#pragma once

#include "base/Http.h"
#include "base/Result.h"
#include "firmware/Catalog.h"

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

// Firmware files on this computer: downloaded once per version into the cache (offline
// installation works from there), or taken from a folder the user chose. Everything here blocks:
// call it on a thread of its own.
namespace b2op::firmware
{

struct LocalFirmware
{
    Manifest manifest;
    /// Each part's file, in the order of the manifest.
    std::vector<std::filesystem::path> files;
    /// Every file matched the checksum the server gave. False: the server gives none.
    bool verified = false;
    /// Taken from the cache (or a folder): nothing was downloaded.
    bool offline = false;
};

class Store
{
  public:
    explicit Store(std::filesystem::path cache) : m_cache(std::move(cache)) {}

    /// The catalog; kept for later, and the kept one when the server cannot be reached
    /// (`fromCache` says so).
    base::Result<Catalog> catalog(const std::string& url, std::stop_token stop = {}, bool* fromCache = nullptr) const;
    /// A version of a board: its manifest and files, downloaded or from the cache. Sizes and
    /// checksums are checked when the manifest has them. `progress`: bytes of all files.
    base::Result<LocalFirmware> fetch(const Entry& entry, const std::string& version, std::stop_token stop = {},
                                      const base::HttpProgress& progress = {}) const;
    /// A folder with a manifest.json and its files.
    static base::Result<LocalFirmware> fromFolder(const std::filesystem::path& folder);

    /// Where a board's version lives in the cache.
    std::filesystem::path folderOf(const Entry& entry, const std::string& version) const;

  private:
    std::filesystem::path m_cache;
};

/// The file matches the part's size and checksum (when the part has them).
base::Result<> checkPart(const Part& part, const std::filesystem::path& file);

} // namespace b2op::firmware
