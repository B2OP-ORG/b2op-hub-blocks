#include "project/Project.h"

#include "base/BuildInfo.h"
#include "base/Sha256.h"
#include "project/ErrorKeys.h"
#include "project/Paths.h"
#include "project/Versions.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::project;

TEST_CASE("SHA-256 gives the known values")
{
    CHECK(base::sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(base::sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(base::sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // Across the boundaries of blocks, fed in pieces.
    const std::string million(1000000, 'a');
    CHECK(base::sha256Hex(million) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    base::Sha256 pieces;
    for (std::size_t i = 0; i < million.size(); i += 63)
        pieces.update(std::string_view(million).substr(i, 63));
    const auto digest = pieces.finish();
    CHECK(digest[0] == 0xcd);
    CHECK(digest[31] == 0xd0);
}

TEST_CASE("Blocks header")
{
    const std::string workspace = R"({"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","x":1,"y":2}]}})";
    const std::string content = std::string(kBlocksHeaderPrefix) + workspace + "\nprint(1)\n";
    const SplitContent split = splitBlocksHeader(content);
    CHECK(split.header == std::string(kBlocksHeaderPrefix) + workspace);
    CHECK(split.body == "print(1)\n");

    SUBCASE("an unparsable header is plain content")
    {
        const SplitContent broken = splitBlocksHeader("# __blocks__: {oops\nx = 1");
        CHECK(broken.header.empty());
        CHECK(broken.body == "# __blocks__: {oops\nx = 1");
    }
    SUBCASE("Windows line endings")
    {
        const std::string windows = std::string(kBlocksHeaderPrefix) + "{}\r\nx\r\n";
        const SplitContent crlf = splitBlocksHeader(windows);
        CHECK(crlf.header == std::string(kBlocksHeaderPrefix) + "{}");
        CHECK(crlf.body == "x\r\n");
    }
    SUBCASE("the mode follows the header, a chosen one wins")
    {
        Project project;
        project.files.push_back({"main.py", content});
        CHECK(project.mode(project.files[0]) == FileMode::Blocks);
        project.setMode("main.py", FileMode::Python);
        CHECK(project.mode(project.files[0]) == FileMode::Python);
        project.files.push_back({"b.py", "x=1"});
        CHECK(project.mode(project.files[1]) == FileMode::Python);
    }
    SUBCASE("new blocks files are what the web app writes")
    {
        CHECK(newBlocksContent() ==
              "# __blocks__: {\"blocks\":{\"languageVersion\":0,\"blocks\":[{\"type\":\"when_program_starts\",\"x\":40,"
              "\"y\":40},{\"type\":\"program_forever\",\"x\":40,\"y\":160}]}}\n");
        CHECK_FALSE(splitBlocksHeader(newBlocksContent()).header.empty());
    }
}

TEST_CASE("Scene files")
{
    CHECK(isSceneFile({"ui.py", "# __scene__: {}\nimport lvgl\n"}));
    CHECK_FALSE(isSceneFile({"ui.txt", "# __scene__: {}\n"}));
    CHECK(splitSceneHeader("# __scene__: {broken\nbody").body == "body");
}

TEST_CASE("Relative paths")
{
    CHECK(normalizeRelPath("/a//b/./c.py/") == "a/b/c.py");
    CHECK(normalizeRelPath("a\\b") == "a/b");
    CHECK(normalizeRelPath(" a / b ") == "a/b");
    CHECK_FALSE(normalizeRelPath("a/../b"));
    CHECK_FALSE(normalizeRelPath("  "));
    CHECK(relDirname("a/b/c.py") == "a/b");
    CHECK(relDirname("c.py").empty());
    CHECK(relJoin("", "x") == "x");
    CHECK(ancestorDirs("a/b/c.py") == std::vector<std::string>{"a", "a/b"});
    CHECK(isWithin("lib/x.py", "lib"));
    CHECK(isWithin("lib", "lib"));
    CHECK_FALSE(isWithin("library/x.py", "lib"));

    const auto taken = [](const std::string& c) { return c == "main.py" || c == "main_1.py"; };
    CHECK(uniqueName("main.py", taken) == "main_2.py");
    CHECK(uniqueName("free.py", taken) == "free.py");
    CHECK(uniqueName("README", [](const std::string& c) { return c == "README"; }) == "README_1");
    CHECK(uniqueName("lib/a.b/c", [](const std::string& c) { return c == "lib/a.b/c"; }) == "lib/a.b/c_1");
}

TEST_CASE("Names that every system accepts")
{
    CHECK_FALSE(checkNamePart("main.py"));
    CHECK_FALSE(checkNamePart("Ő és ű.py"));
    CHECK(checkNamePart("a:b") == errors::kNameCharacters);
    CHECK(checkNamePart("what?") == errors::kNameCharacters);
    CHECK(checkNamePart("tab\there") == errors::kNameCharacters);
    CHECK(checkNamePart("end.") == errors::kNameEnd);
    CHECK(checkNamePart("end ") == errors::kNameEnd);
    CHECK(checkNamePart("CON") == errors::kNameReserved);
    CHECK(checkNamePart("nul.txt") == errors::kNameReserved);
    CHECK(checkNamePart("com7.py") == errors::kNameReserved);
    CHECK_FALSE(checkNamePart("console.py"));
    CHECK(checkNamePart("..") == errors::kNameInvalid);
    CHECK(checkRelPath("lib/aux/x.py") == errors::kNameReserved);
    CHECK_FALSE(checkRelPath("lib/x.py"));
}

TEST_CASE("Paths on the hub")
{
    CHECK(sanitizeFilename("Sync Test") == "sync_test");
    CHECK(sanitizeFilename("  !! ") == "program");
    CHECK(sanitizeFilename("Árvíztűrő Robot") == "rv_zt_r_robot");
    CHECK(deviceRelPath("lib/my file.py") == "lib/my_file.py");
    CHECK(deviceRelPath(".hidden/x") == "_hidden/x");
    CHECK(sanitizeSegment("") == "_");
    CHECK(sanitizeSegment("..x") == "_x");
    CHECK(devJoin("/sd/", "a") == "/sd/a");
    CHECK(devJoin("/", "a") == "/a");
    CHECK(devParent("/sd/a/b") == "/sd/a");
    CHECK(devParent("/sd") == "/");
    CHECK(devBaseName("/sd/a/") == "a");
}

TEST_CASE("Kinds of files")
{
    const auto label = [](std::string_view name) { return kindLabelKey(fileKindByName(name)); };
    CHECK(label("main.py") == "files.kinds.python");
    CHECK(label("/sd/lib/util.PYI") == "files.kinds.python");
    CHECK(label("pad.remote") == "files.kinds.remote");
    CHECK(label("logo.PNG") == "files.kinds.image");
    CHECK(label("lib.mpy") == "files.kinds.mpy");
    CHECK(label("settings.json") == "files.kinds.json");
    CHECK(label("beep.wav") == "files.kinds.audio");
    CHECK(label("firmware.bin") == "files.kinds.binary");
    CHECK(label("backup.tar.gz") == "files.kinds.archive");
    CHECK(label("font.bdf") == "files.kinds.font");
    CHECK(label("README") == "files.kinds.file");
    CHECK(label(".hidden") == "files.kinds.file");
    CHECK(label("thing.xyz") == "files.kinds.file");

    Project project;
    project.files = {{"a.py", "print(1)"}, {"b.py", ""}, {"a.png", "", true}, {"notes.txt", ""}};
    project.setMode("b.py", FileMode::Blocks);
    CHECK(fileKindOf(project, project.files[0]) == FileKind::Python);
    CHECK(fileKindOf(project, project.files[1]) == FileKind::Blocks);
    CHECK(fileKindOf(project, project.files[2]) == FileKind::Image);
    CHECK(fileKindOf(project, project.files[3]) == FileKind::Text);
}

TEST_CASE("Hub bindings")
{
    Project project;
    project.bind("A", std::string("main.py"), "Rex");
    project.bind("B", std::string("b.py"));
    project.bind("A", std::string("b.py"));
    CHECK(project.hubs == std::vector<HubBinding>{{"A", "b.py", "Rex"}, {"B", "b.py", ""}});
    project.bind("A", std::nullopt);
    CHECK(project.hubs == std::vector<HubBinding>{{"B", "b.py", ""}});
    CHECK(project.binding("B"));
    CHECK_FALSE(project.binding(""));
}

TEST_CASE("Files and folders change together with what names them")
{
    Project project = newProject("Robots", FileMode::Python);
    createFile(project, "", "b.py", "B = 1\n", FileMode::Python);
    project.files.push_back({"ctl.remote", "{\n  \"files\": [\n    \"b.py\",\n    \"main.py\"\n  ]\n}\n"});
    project.bind("00000000000A", std::string("b.py"));
    project.setFileBoard("b.py", "B2OP Hub");
    project.unassigned.push_back({"Robot 2", "b.py"});
    project.tidy();

    SUBCASE("renaming a file")
    {
        CHECK_FALSE(renameFile(project, "b.py", "lib/c.py"));
        CHECK(project.file("lib/c.py"));
        CHECK_FALSE(project.file("b.py"));
        CHECK(project.hubs[0].entry == "lib/c.py");
        CHECK(project.unassigned[0].entry == "lib/c.py");
        CHECK(project.fileBoards() == std::map<std::string, std::string>{{"lib/c.py", "B2OP Hub"}});
        CHECK(project.explicitMode("lib/c.py") == FileMode::Python);
        CHECK(project.file("ctl.remote")->content ==
              "{\n  \"files\": [\n    \"lib/c.py\",\n    \"main.py\"\n  ]\n}\n");
        CHECK(project.folders == std::vector<std::string>{"lib"});
    }
    SUBCASE("refused names")
    {
        CHECK(renameFile(project, "b.py", "MAIN.PY")->key == errors::kExists);
        CHECK(renameFile(project, "b.py", "../x.py")->key == errors::kNameInvalid);
        CHECK(renameFile(project, "b.py", "x:y.py")->key == errors::kNameCharacters);
        CHECK(renameFile(project, "gone.py", "x.py")->key == errors::kNotFound);
        // Only the case: the same file.
        CHECK_FALSE(renameFile(project, "b.py", "B.py"));
        CHECK(project.file("B.py"));
    }
    SUBCASE("folders")
    {
        CHECK_FALSE(createFolder(project, "lib/deep"));
        CHECK(createFolder(project, "lib")->key == errors::kExists);
        CHECK_FALSE(renameFile(project, "b.py", "lib/b.py"));
        CHECK(renameFolder(project, "lib", "lib/x")->key == errors::kIntoItself);
        CHECK_FALSE(renameFolder(project, "lib", "pkg"));
        CHECK(project.file("pkg/b.py"));
        CHECK(project.hubs[0].entry == "pkg/b.py");
        CHECK(project.folders == std::vector<std::string>{"pkg", "pkg/deep"});
        deleteFolder(project, "pkg");
        CHECK_FALSE(project.file("pkg/b.py"));
        CHECK(project.folders.empty());
        CHECK_FALSE(project.explicitMode("pkg/b.py"));
        // A binding of a deleted file stays: the dialog shows it as missing.
        CHECK(project.hubs[0].entry == "pkg/b.py");
    }
    SUBCASE("new, duplicated and merged files get free names")
    {
        CHECK(createFile(project, "", "main.py", "", std::nullopt) == "main_1.py");
        CHECK(duplicateFile(project, "b.py") == "b_1.py");
        CHECK(project.explicitMode("b_1.py") == FileMode::Python);
        const std::vector<std::string> paths =
            mergeFiles(project, {{"b.py", "new"}, {"lib/n.py", "n"}, {"../bad", "x"}}, false);
        CHECK(paths == std::vector<std::string>{"b_2.py", "lib/n.py"});
        CHECK(mergeFiles(project, {{"B.PY", "over"}}, true) == std::vector<std::string>{"b.py"});
        CHECK(project.file("b.py")->content == "over");
    }
}

TEST_CASE("Project versions")
{
    CHECK(majorMinor("2.8.3-beta.1") == "2.8");
    CHECK(projectCompat("2.8.0", "2.8.5") == Compat::Same);
    CHECK(projectCompat("2.9.0", "2.8.5") == Compat::Newer);
    CHECK(projectCompat("2.7.9", "2.8.0") == Compat::Older);
    CHECK(projectCompat("2.10.0", "2.9.0") == Compat::Newer);
    CHECK(projectCompat("", "2.8.0") == Compat::Same);
    CHECK(stampVersion("2.8.3", "2.8.1") == "2.8.3");
    CHECK(stampVersion("2.8.0", "2.8.1") == "2.8.1");
    CHECK(stampVersion("", "2.8.1") == "2.8.1");
    CHECK(stampVersion("2.7.0", "2.8.1") == "2.8.1");
    CHECK(newProject("A", FileMode::Blocks).version == base::appVersion());
}

TEST_CASE("Ids look like the web app's")
{
    const std::string id = newId();
    CHECK(id.size() == 36);
    CHECK(id[14] == '4');
    CHECK(id != newId());
}
