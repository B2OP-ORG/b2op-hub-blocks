#include "project/Manifest.h"

#include "base/Sha256.h"
#include "project/Zip.h"

#include <doctest/doctest.h>

#include <miniz.h>

using namespace b2op;
using namespace b2op::project;
using base::Json;

namespace
{

Project sample()
{
    Project p = newProject("Robots", FileMode::Python);
    p.files[0].content = "print('main')\n";
    p.files.push_back({"lib/b.py", "B = 1\n"});
    p.setMode("lib/b.py", FileMode::Python);
    p.folders = {"empty", "lib"};
    p.hubs = {{"00000000000A", "main.py", "Rex"}, {"00000000000B", "lib/b.py", ""}};
    p.tidy();
    return p;
}

Entries entriesOf(const Exported& exported)
{
    Entries entries;
    for (const auto& [path, bytes] : exported.files)
        entries.files[path] = bytes;
    entries.folders = exported.emptyFolders;
    return entries;
}

} // namespace

TEST_CASE("Manifest round trip: id, hub bindings, modes and folders")
{
    const Project p = sample();
    const Exported exported = projectToEntries(p, {});
    CHECK(exported.emptyFolders == std::vector<std::string>{"empty"});
    const Json m = *parseManifest(entriesOf(exported).files.at(std::string(kManifestName)));
    CHECK(m["format"] == "b2op-project");
    CHECK(m["version"] == 3);
    CHECK(m["id"] == p.id);
    CHECK(m["hubs"][0] == Json{{"chipId", "00000000000A"}, {"entry", "main.py"}, {"name", "Rex"}});
    CHECK(m["hubs"][1] == Json{{"chipId", "00000000000B"}, {"entry", "lib/b.py"}});
    CHECK(m["modes"] == Json{{"main.py", "python"}, {"lib/b.py", "python"}});

    const Imported back = projectFromEntries(entriesOf(exported), "x");
    CHECK_FALSE(back.newId);
    CHECK(back.project.id == p.id);
    CHECK(back.project.hubs == p.hubs);
    CHECK(back.project.folders == std::vector<std::string>{"empty", "lib"});
    REQUIRE(back.project.files.size() == 2);
    CHECK(back.project.files[0].path == "lib/b.py");
    CHECK(back.project.files[1].content == "print('main')\n");
    CHECK(back.project.title == "Robots");
}

TEST_CASE("A manifest written by the web app comes back byte for byte")
{
    const std::string web = R"({
  "format": "b2op-project",
  "version": 3,
  "id": "4b3f2a1e-0000-4000-8000-000000000001",
  "title": "Árvíztűrő \"robot\"",
  "settings": {
    "liveMode": false,
    "board": "Generic ESP32-S3",
    "fileBoards": {
      "b.py": "B2OP Hub"
    },
    "futureSetting": [
      1,
      2.5
    ]
  },
  "modes": {
    "main.py": "blocks",
    "b.py": "python"
  },
  "folders": [
    "empty",
    "lib"
  ],
  "hubs": [
    {
      "chipId": "3C84AABBCCDD",
      "entry": "main.py",
      "name": "Rex"
    }
  ],
  "unassigned": [
    {
      "name": "Robot 2",
      "entry": "b.py"
    }
  ],
  "sources": {
    "pic.png": {
      "hash": "HASH",
      "type": "image/jpeg",
      "size": 4,
      "width": 300,
      "height": 200,
      "crop": {
        "x": 1,
        "y": 2,
        "w": 30,
        "h": 20
      }
    }
  },
  "editorVersion": "2.22.0",
  "fromTheFuture": {
    "kept": true
  }
}
)";
    const std::string original = "orig";
    std::string manifest = web;
    manifest.replace(manifest.find("HASH"), 4, base::sha256Hex(original));
    Entries entries;
    entries.files = {{std::string(kManifestName), manifest},
                     {"main.py", "# __blocks__: {}\n"},
                     {"b.py", ""},
                     {"lib/x.py", ""},
                     {"pic.png", "\x89PNG"},
                     {".b2op-originals/" + base::sha256Hex(original), original}};
    entries.folders = {"empty", "lib"};
    const Imported imported = projectFromEntries(entries, "x");
    CHECK_FALSE(imported.migrated);
    CHECK(manifestText(imported.project) == manifest);
    CHECK(imported.project.board() == "Generic ESP32-S3");
    CHECK(imported.project.extra == Json{{"fromTheFuture", {{"kept", true}}}});
    CHECK(imported.originals.size() == 1);

    SUBCASE("the hub's copy has no sources, and hub paths as on the hub")
    {
        Project p = imported.project;
        p.hubs[0].entry = "lib/my file.py";
        const Json hub = *parseManifest(manifestText(p, {.sources = false, .hubPaths = true}));
        CHECK_FALSE(hub.contains("sources"));
        CHECK(hub["hubs"][0]["entry"] == "lib/my_file.py");
    }
    SUBCASE("an image whose original is missing loses its source")
    {
        Entries without = entries;
        without.files.erase(".b2op-originals/" + base::sha256Hex(original));
        CHECK(projectFromEntries(without, "x").project.sources.empty());
    }
}

TEST_CASE("Old manifests")
{
    SUBCASE("version 1 of zip exports: no id, no hubs")
    {
        Entries entries;
        entries.files = {{"main.py", "x"},
                         {std::string(kManifestName),
                          R"({"format":"b2op-project-zip","version":1,"title":"Old","settings":{},"modes":{"main.py":"blocks"},"folders":[]})"}};
        const Imported imported = projectFromEntries(entries, "fallback");
        CHECK(imported.project.title == "Old");
        CHECK(imported.project.hubs.empty());
        CHECK(imported.project.explicitMode("main.py") == FileMode::Blocks);
        CHECK(imported.newId);
        CHECK(imported.migrated);
    }
    SUBCASE("version 2: roles wait for a hub, layouts name their files")
    {
        Entries entries;
        entries.files = {
            {"main.py", "x"},
            {"b.py", ""},
            {"ctl.remote", R"({"format":"b2op-remote","version":1,"widgets":[],"roles":["r1","gone"]})"},
            {std::string(kManifestName),
             R"({"format":"b2op-project","version":2,"id":"old","title":"Old","settings":{},"modes":{},"folders":[],
                 "targets":[{"id":"r1","role":"Robot 1","entry":"main.py","board":"Generic ESP32-S3"},
                            {"id":"r2","role":"Robot 2","entry":"b.py"}]})"}};
        const Imported imported = projectFromEntries(entries, "fallback");
        CHECK(imported.migrated);
        CHECK(imported.project.hubs.empty());
        CHECK(imported.project.unassigned ==
              std::vector<UnassignedEntry>{{"Robot 1", "main.py"}, {"Robot 2", "b.py"}});
        CHECK(imported.project.fileBoards() == std::map<std::string, std::string>{{"main.py", "Generic ESP32-S3"}});
        const Json layout = Json::parse(imported.project.file("ctl.remote")->content);
        CHECK(layout["files"] == Json{"main.py"});
        CHECK_FALSE(layout.contains("roles"));
        CHECK_FALSE(manifestOf(imported.project).contains("targets"));
    }
    SUBCASE("no manifest: the folder's name, a new id, nothing unknown")
    {
        Entries entries;
        entries.files = {{"main.py", "print(1)"}, {"data.bin", std::string("\xff\xfe\x00\x80", 4)}};
        const Imported imported = projectFromEntries(entries, "plain");
        CHECK(imported.project.title == "plain");
        CHECK(imported.newId);
        CHECK_FALSE(imported.hadManifest);
        CHECK(imported.skipped == std::vector<std::string>{"data.bin"});
        CHECK(imported.project.files.size() == 1);
    }
}

TEST_CASE("Zip files")
{
    SUBCASE("round trip of files, folders and modes")
    {
        Project p = newProject("Zippy", FileMode::Blocks);
        p.files.push_back({"lib/util.py", "def f():\n    pass\n"});
        p.setMode("lib/util.py", FileMode::Python);
        p.folders = {"empty"};
        p.tidy();
        const base::Result<std::string> zip = projectToZip(p, {});
        REQUIRE(zip);
        const base::Result<Imported> back = zipToProject(*zip, "fallback");
        REQUIRE(back);
        CHECK(back->skipped.empty());
        CHECK(back->project.title == "Zippy");
        CHECK(back->project.files.size() == 2);
        CHECK(back->project.explicitMode("main.py") == FileMode::Blocks);
        CHECK(back->project.folders == std::vector<std::string>{"empty", "lib"});
        // A copy: without the id of the original.
        CHECK(back->newId);
        CHECK(back->project.id != p.id);
    }
    SUBCASE("one folder around everything goes, files that are not text are skipped")
    {
        mz_zip_archive zip{};
        REQUIRE(mz_zip_writer_init_heap(&zip, 0, 0));
        REQUIRE(mz_zip_writer_add_mem(&zip, "proj/main.py", "print(1)", 8, 6));
        REQUIRE(mz_zip_writer_add_mem(&zip, "proj/img.bin", "\xff\xfe\x00\x80", 4, 6));
        REQUIRE(mz_zip_writer_add_mem(&zip, "__MACOSX/proj/._main.py", "x", 1, 6));
        void* buffer = nullptr;
        std::size_t size = 0;
        REQUIRE(mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size));
        const std::string bytes(static_cast<const char*>(buffer), size);
        mz_free(buffer);
        mz_zip_writer_end(&zip);
        const base::Result<Imported> imported = zipToProject(bytes, "");
        REQUIRE(imported);
        CHECK(imported->project.title == "proj");
        CHECK(imported->project.files.size() == 1);
        CHECK(imported->skipped == std::vector<std::string>{"img.bin"});
    }
    SUBCASE("images and their originals travel along")
    {
        Project p = newProject("Pics", FileMode::Python);
        p.files.push_back({"images/logo.png", std::string("\x89PNG\r\n\x1a\n\x01\x02", 10), true});
        const std::string original = "\x09\x08\x07\x06";
        p.sources["images/logo.png"] = Json{{"hash", base::sha256Hex(original)}, {"type", "image/jpeg"}, {"size", 4}};
        p.tidy();
        const base::Result<Imported> back =
            zipToProject(*projectToZip(p, {{base::sha256Hex(original), original}}), "x");
        REQUIRE(back);
        const ProjectFile* logo = back->project.file("images/logo.png");
        REQUIRE(logo);
        CHECK(logo->binary);
        CHECK(logo->content == p.file("images/logo.png")->content);
        CHECK(back->project.sources["images/logo.png"] == p.sources["images/logo.png"]);
        CHECK(back->originals.at(base::sha256Hex(original)) == original);
        CHECK_FALSE(back->project.file(".b2op-originals/" + base::sha256Hex(original)));
        // Without the original's bytes, the source is left out.
        CHECK(zipToProject(*projectToZip(p, {}), "x")->project.sources.empty());
    }
    SUBCASE("damaged zip")
    {
        CHECK_FALSE(zipToProject("not a zip", "x"));
    }
}
