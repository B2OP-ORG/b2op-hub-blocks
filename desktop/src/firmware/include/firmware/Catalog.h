#pragma once

#include "base/Json.h"
#include "base/Result.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The firmware the updater installs (a port of src/device/firmwareCatalog.ts and fwVersion.ts):
// the catalog on the firmware server lists board name → revision → latest version, the manifest
// of each version, texts for the user; a version's manifest lists the chip and the files with
// their flash offsets.
namespace b2op::firmware
{

inline constexpr std::string_view kCatalogUrl = "https://fw.b2op.com/bin/manifest.json";
/// Overrides the address, for tests and development.
inline constexpr std::string_view kCatalogUrlVariable = "B2OP_FW_CATALOG_URL";

// ── Versions ─────────────────────────────────────────────────────────────────────────────────

/// "v1.2.3" or "1.2.3"; missing parts are 0.
std::array<int, 3> parseSemver(std::string_view version);
bool isNewer(std::string_view latest, std::string_view current);
/// Development builds ("-dirty", "+hash") are never offered an update.
bool isDevBuild(std::string_view version);

// ── Catalog ──────────────────────────────────────────────────────────────────────────────────

struct Entry
{
    /// As HELLO says: "B2OP Hub", "v1.1.0".
    std::string board;
    std::string revision;
    std::string latestVersion;
    /// Manifest of the latest version, absolute.
    std::string manifestUrl;
    /// Every hosted version → its manifest (absolute), oldest first.
    std::vector<std::pair<std::string, std::string>> versions;
    std::string folder;
    std::string description;
    /// What to do first ("Turn off the hub.").
    std::string prepare;
    /// How to get the board into its bootloader when its port does not come.
    std::string bootHint;
    std::string category;
    std::vector<std::string> aliases;

    /// The manifest of a version; empty if it is not hosted.
    std::string manifestOf(std::string_view version) const;
};

class Catalog
{
  public:
    Catalog() = default;
    /// Catalog JSON: board name → revision → entry. Entries without a version or manifest are
    /// left out; relative manifest addresses are resolved against `url`.
    static Catalog parse(const base::Json& json, std::string_view url);

    const std::vector<Entry>& entries() const { return m_entries; }
    const Entry* find(std::string_view board, std::string_view revision) const;
    /// Board names, in catalog order.
    std::vector<std::string> boards() const;
    std::vector<const Entry*> revisions(std::string_view board) const;

    static constexpr std::string_view kOtherCategory = "Other";
    struct Board
    {
        std::string board;
        std::string category;
        std::vector<std::string> aliases;
        /// The aliases that match the search (all without one).
        std::vector<std::string> matchedAliases;
    };
    struct Group
    {
        std::string category;
        std::vector<Board> boards;
    };
    /// By category (alphabetical, "Other" last; boards alphabetical inside); every word of
    /// `query` must be in the name, category, description or an alias.
    std::vector<Group> groups(std::string_view query = {}) const;

  private:
    std::vector<Entry> m_entries;
};

// ── Manifest of one version ──────────────────────────────────────────────────────────────────

struct Part
{
    std::string path;
    /// Absolute address of the file.
    std::string url;
    std::uint32_t offset = 0;
    /// Checked when the server gives them.
    std::optional<std::string> sha256;
    std::optional<std::uint64_t> size;
};

struct Manifest
{
    std::string name;
    std::string version;
    /// "ESP32-S3".
    std::string chipFamily;
    std::vector<Part> parts;
    /// Every part has a checksum.
    bool verifiable() const;
};

/// esp-web-tools manifest; the first build is used.
base::Result<Manifest> parseManifest(const base::Json& json, std::string_view url);
/// esptool's --chip for a chip family: "ESP32-S3" → "esp32s3".
std::string chipArgument(std::string_view chipFamily);

} // namespace b2op::firmware
