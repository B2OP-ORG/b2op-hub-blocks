// Projects written and read by the web app's own code (npm run export-desktop writes
// tests/data/golden/projects.json from src/project/serialize.ts): the desktop app must write the
// same bytes and read the same projects.

#include "project/Folder.h"
#include "project/Manifest.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Json.h"
#include "base/Sha256.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

#include <map>

using namespace b2op;
using namespace b2op::project;
using base::Json;
namespace fs = std::filesystem;

namespace
{

Json golden()
{
    return base::readJsonFile(fs::path(B2OP_TEST_DATA) / "golden" / "projects.json").value();
}

std::string decode(const Json& bytes)
{
    if (bytes.contains("text"))
        return bytes["text"].get<std::string>();
    static constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    unsigned value = 0;
    int bits = 0;
    for (const char c : bytes["base64"].get<std::string>())
    {
        const std::size_t index = kAlphabet.find(c);
        if (index == std::string_view::npos)
            continue;
        value = (value << 6) | static_cast<unsigned>(index);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            result += static_cast<char>((value >> bits) & 0xff);
        }
    }
    return result;
}

std::map<std::string, std::string> filesOf(const Json& list)
{
    std::map<std::string, std::string> files;
    for (const auto& [path, bytes] : list.items())
        files[path] = decode(bytes);
    return files;
}

} // namespace

TEST_CASE("Projects written by the web app are written the same way here")
{
    for (const Json& sample : golden()["written"])
    {
        CAPTURE(sample["name"].get<std::string>());
        const std::map<std::string, std::string> files = filesOf(sample["files"]);
        Entries entries;
        entries.files = files;
        entries.folders = sample["emptyDirs"].get<std::vector<std::string>>();
        const Imported imported = projectFromEntries(entries, "fallback");
        CHECK_FALSE(imported.newId);
        CHECK_FALSE(imported.migrated);
        CHECK(imported.skipped.empty());

        // As a zip: the same files, byte for byte.
        const Exported exported = projectToEntries(imported.project, imported.originals);
        std::map<std::string, std::string> again(exported.files.begin(), exported.files.end());
        CHECK(again == files);
        CHECK(exported.emptyFolders == entries.folders);

        // As a folder, written anew and read back: the same bytes.
        const test::TemporaryDirectory directory;
        DiskState state;
        REQUIRE(writeProjectFolder(directory.path(), imported.project, state, imported.originals));
        for (const auto& [path, bytes] : files)
        {
            CAPTURE(path);
            CHECK(base::readFile(directory.path() / base::pathFromUtf8(path)).value() == bytes);
        }
        for (const std::string& folder : entries.folders)
            CHECK(fs::is_directory(directory.path() / base::pathFromUtf8(folder)));
        const base::Result<FolderRead> read = readProjectFolder(directory.path());
        REQUIRE(read);
        CHECK(manifestText(read->imported.project) == files.at(std::string(kManifestName)));
        CHECK(read->imported.project.sources == imported.project.sources);
    }
}

TEST_CASE("Folders are read as the web app reads them")
{
    for (const Json& sample : golden()["read"])
    {
        CAPTURE(sample["name"].get<std::string>());
        Entries entries;
        entries.files = filesOf(sample["input"]);
        entries.folders = sample["dirs"].get<std::vector<std::string>>();
        const Imported imported = projectFromEntries(entries, "fallback");
        const Project& p = imported.project;
        const Json& expected = sample["result"];

        CHECK(p.title == expected["title"].get<std::string>());
        if (expected.contains("id"))
            CHECK(p.id == expected["id"].get<std::string>());
        else
            CHECK(imported.newId);
        CHECK(p.version == expected["version"].get<std::string>());
        CHECK(p.settings == expected["settings"]);
        CHECK(p.folders == expected["folders"].get<std::vector<std::string>>());
        std::vector<HubBinding> hubs;
        for (const Json& hub : expected["hubs"])
            hubs.push_back({hub["chipId"], hub["entry"], hub.value("name", std::string())});
        CHECK(p.hubs == hubs);
        std::vector<UnassignedEntry> unassigned;
        for (const Json& entry : expected["unassigned"])
            unassigned.push_back({entry["name"], entry["entry"]});
        CHECK(p.unassigned == unassigned);
        CHECK(imported.skipped == expected["skipped"].get<std::vector<std::string>>());

        // The web app sorts files with localeCompare; the order of the list does not matter.
        REQUIRE(p.files.size() == expected["files"].size());
        for (const Json& file : expected["files"])
        {
            const std::string name = file["name"];
            CAPTURE(name);
            const ProjectFile* mine = p.file(name);
            REQUIRE(mine);
            if (file.contains("hash"))
            {
                CHECK(mine->binary);
                CHECK(base::sha256Hex(mine->content) == file["hash"].get<std::string>());
            }
            else
            {
                CHECK(mine->content == file["content"].get<std::string>());
            }
            const std::optional<FileMode> mode = p.explicitMode(name);
            if (file.contains("mode"))
                CHECK(mode == (file["mode"] == "blocks" ? FileMode::Blocks : FileMode::Python));
            else
                CHECK_FALSE(mode);
        }
    }
}
