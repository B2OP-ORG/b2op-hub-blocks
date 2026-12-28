#include "project/Folder.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Strings.h"
#include "project/ErrorKeys.h"
#include "project/Workspace.h"

#include <doctest/doctest.h>
#include <fmt/format.h>

#include <thread>

using namespace b2op;
using namespace b2op::project;
namespace fs = std::filesystem;

namespace
{

Project sample()
{
    Project p = newProject("Robots", FileMode::Python);
    p.files[0].content = "print('main')\n";
    p.files.push_back({"lib/b.py", "B = 1\n"});
    p.folders = {"empty", "lib"};
    p.hubs = {{"00000000000A", "main.py", "Rex"}};
    p.tidy();
    return p;
}

std::string read(const fs::path& file)
{
    return base::readFile(file).value_or("<missing>");
}

void put(const fs::path& file, std::string_view content)
{
    REQUIRE(base::writeFile(file, content));
}

/// Changes the time of a file, as an edit a moment later would.
void touch(const fs::path& file, int seconds = 5)
{
    fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(seconds));
}

std::vector<std::string> sorted(std::vector<std::string> list)
{
    std::ranges::sort(list);
    return list;
}

} // namespace

TEST_CASE("A project folder is written, read back, and only changes are written")
{
    const test::TemporaryDirectory directory;
    const fs::path folder = directory.path() / base::pathFromUtf8("Robots ő");
    const Project p = sample();
    DiskState state;
    REQUIRE(writeProjectFolder(folder, p, state));
    touch(folder / "lib/b.py", -100);
    CHECK(read(folder / "main.py") == "print('main')\n");
    CHECK(read(folder / "lib/b.py") == "B = 1\n");
    CHECK(fs::is_directory(folder / "empty"));
    CHECK(read(folder / "b2op-project.json") == manifestText(p));

    const base::Result<FolderRead> back = readProjectFolder(folder);
    REQUIRE(back);
    CHECK(back->imported.project.id == p.id);
    CHECK(back->imported.project.hubs == p.hubs);
    CHECK_FALSE(back->imported.newId);
    CHECK(manifestText(back->imported.project) == manifestText(p));
    CHECK(back->state.written == state.written);

    // Only main.py changes; the time of lib/b.py tells that it was left alone.
    const auto before = fs::last_write_time(folder / "lib/b.py");
    Project changed = p;
    changed.file("main.py")->content = "print(2)\n";
    DiskState again = back->state;
    REQUIRE(writeProjectFolder(folder, changed, again));
    CHECK(read(folder / "main.py") == "print(2)\n");
    CHECK(fs::last_write_time(folder / "lib/b.py") == before);
    // Nothing temporary left behind.
    CHECK(std::distance(fs::directory_iterator(folder), fs::directory_iterator()) == 4);
    // What we wrote ourselves is no outside change.
    CHECK(diskChanges(folder, again)->empty());
}

TEST_CASE("Only files the program knows are deleted")
{
    const test::TemporaryDirectory directory;
    const fs::path folder = directory.path() / "robots";
    put(folder / ".git/HEAD", "ref");
    put(folder / "notes.txt", "mine");
    put(folder / "data.bin", std::string("\xff\xfe\x00\x80", 4));
    base::Result<FolderRead> read0 = readProjectFolder(folder);
    REQUIRE(read0);
    CHECK(read0->imported.skipped == std::vector<std::string>{"data.bin"});

    Project p = read0->imported.project;
    p.files.push_back({"main.py", "x"});
    p.files.push_back({"lib/b.py", "b"});
    p.tidy();
    DiskState state = read0->state;
    REQUIRE(writeProjectFolder(folder, p, state));
    // notes.txt is a project file now, removed from the project: it goes. The others stay.
    deleteFile(p, "notes.txt");
    deleteFolder(p, "lib");
    REQUIRE(writeProjectFolder(folder, p, state));
    CHECK_FALSE(fs::exists(folder / "lib"));
    CHECK_FALSE(fs::exists(folder / "notes.txt"));
    CHECK(read(folder / ".git/HEAD") == "ref");
    CHECK(fs::exists(folder / "data.bin"));
}

TEST_CASE("Hidden folders, caches and big files are not read")
{
    const test::TemporaryDirectory directory;
    const fs::path folder = directory.path() / "plain";
    put(folder / "main.py", "print(1)");
    put(folder / "__pycache__/main.cpython.pyc", std::string(1, '\0'));
    put(folder / ".git/config", "x");
    put(folder / ".hidden.py", "x");
    put(folder / "big.txt", std::string(kMaxFileBytes + 1, 'x'));
    const base::Result<FolderRead> result = readProjectFolder(folder);
    REQUIRE(result);
    const Project& p = result->imported.project;
    CHECK(result->imported.newId);
    CHECK(p.title == "plain");
    REQUIRE(p.files.size() == 1);
    CHECK(p.files[0].path == "main.py");
    CHECK(result->tooLarge == std::vector<std::string>{"big.txt"});
    CHECK(p.folders.empty());
}

TEST_CASE("What a crash during saving leaves behind is not read")
{
    // A crash between writing the temporary file and renaming it: the old file is complete,
    // the new one is a hidden file next to it.
    const test::TemporaryDirectory directory;
    put(directory.path() / "main.py", "old");
    put(directory.path() / ".main.py.4711-0.tmp", "new, half wri");
    const base::Result<FolderRead> result = readProjectFolder(directory.path());
    REQUIRE(result);
    REQUIRE(result->imported.project.files.size() == 1);
    CHECK(result->imported.project.files[0].content == "old");
    // Writing never produces such a file in the open.
    DiskState state = result->state;
    Project p = result->imported.project;
    p.file("main.py")->content = "new";
    REQUIRE(writeProjectFolder(directory.path(), p, state));
    for (const auto& entry : fs::directory_iterator(directory.path()))
    {
        const std::string name = base::pathToUtf8(entry.path().filename());
        CHECK((name.starts_with(".") || name == "main.py" || name == "b2op-project.json"));
    }
}

TEST_CASE("Too many files")
{
    const test::TemporaryDirectory directory;
    for (std::size_t i = 0; i <= kMaxFiles; ++i)
        put(directory.path() / fmt::format("f{}.py", i), "");
    const base::Result<FolderRead> result = readProjectFolder(directory.path());
    REQUIRE_FALSE(result);
    CHECK(result.error().key == errors::kTooManyFiles);
}

TEST_CASE("Changes made by other programs")
{
    const test::TemporaryDirectory directory;
    const fs::path folder = directory.path() / "robots";
    DiskState state;
    REQUIRE(writeProjectFolder(folder, sample(), state));
    CHECK(diskChanges(folder, state)->empty());

    put(folder / "main.py", "print('outside')\n");
    touch(folder / "main.py");
    put(folder / "new.py", "n");
    fs::remove(folder / "lib/b.py");
    put(folder / ".hidden", "not counted");
    const base::Result<DiskChanges> changes = diskChanges(folder, state);
    REQUIRE(changes);
    CHECK(changes->changed == std::vector<std::string>{"main.py"});
    CHECK(changes->added == std::vector<std::string>{"new.py"});
    CHECK(changes->removed == std::vector<std::string>{"lib/b.py"});

    CHECK(readProjectFile(folder, "main.py", state).value() == "print('outside')\n");
    CHECK(diskChanges(folder, state)->changed.empty());

    SUBCASE("a folder that is gone")
    {
        fs::remove_all(folder);
        CHECK_FALSE(diskChanges(folder, state));
    }
}

TEST_CASE("Names that differ only in case are reported")
{
    const test::TemporaryDirectory directory;
    put(directory.path() / "a.py", "1");
    put(directory.path() / "A.py", "2");
    if (std::distance(fs::directory_iterator(directory.path()), fs::directory_iterator()) < 2)
        return; // this file system ignores case
    const base::Result<FolderRead> result = readProjectFolder(directory.path());
    REQUIRE(result);
    CHECK(sorted(result->caseConflicts) == std::vector<std::string>{"A.py", "a.py"});
}

#ifndef _WIN32
TEST_CASE("A folder that cannot be written keeps the state of what was done")
{
    const test::TemporaryDirectory directory;
    const fs::path folder = directory.path() / "robots";
    DiskState state;
    REQUIRE(writeProjectFolder(folder, sample(), state));
    fs::permissions(folder / "lib", fs::perms::owner_read | fs::perms::owner_exec);
    Project p = sample();
    p.file("main.py")->content = "changed";
    p.file("lib/b.py")->content = "changed";
    p.id = "same";
    const base::Result<> written = writeProjectFolder(folder, p, state);
    fs::permissions(folder / "lib", fs::perms::owner_all);
    if (written)
        return; // running as root
    // The manifest went, lib/b.py did not; the next attempt writes the rest.
    CHECK(state.written.at("b2op-project.json") == contentHash(manifestText(p)));
    CHECK(state.written.at("lib/b.py") != contentHash("changed"));
    REQUIRE(writeProjectFolder(folder, p, state));
    CHECK(read(folder / "lib/b.py") == "changed");
}
#endif

TEST_CASE("Workspaces")
{
    const test::TemporaryDirectory directory;
    const fs::path workspace = directory.path() / "B2OP";
    DiskState state;
    Project robot = sample();
    REQUIRE(writeProjectFolder(workspace / "robots", robot, state));
    put(workspace / "plain/main.py", "x");
    put(workspace / "notes/readme.txt", "not a project");
    put(workspace / ".hidden/main.py", "x");

    const base::Result<std::vector<WorkspaceEntry>> list = listWorkspace(workspace);
    REQUIRE(list);
    REQUIRE(list->size() == 2);
    CHECK((*list)[0].title == "plain");
    CHECK((*list)[0].id.empty());
    CHECK((*list)[1].title == "Robots");
    CHECK((*list)[1].id == robot.id);
    CHECK((*list)[1].updated > 0);

    CHECK(freeProjectFolder(workspace, "Robots!").filename() == "robots_2");
    CHECK(freeProjectFolder(workspace, "Robots", workspace / "robots").filename() == "robots");
    CHECK(freeProjectFolder(workspace, "New one").filename() == "new_one");

    REQUIRE(copyFolder(workspace / "robots", workspace / "copy"));
    CHECK(read(workspace / "copy/lib/b.py") == "B = 1\n");
    CHECK_FALSE(copyFolder(workspace / "robots", workspace / "copy"));
    CHECK(renameFolder(workspace / "copy", workspace / "plain").error().key == errors::kFolderExists);
    REQUIRE(renameFolder(workspace / "copy", workspace / "moved"));
    CHECK(fs::exists(workspace / "moved/main.py"));
    REQUIRE(deleteFolder(workspace / "moved"));
    CHECK_FALSE(fs::exists(workspace / "moved"));
}

#ifndef _WIN32
TEST_CASE("The trash keeps what was deleted, with a note where it was")
{
    const test::TemporaryDirectory directory;
    const fs::path data = directory.path() / "data";
    fs::create_directories(data);
    const std::optional<std::string> old = base::Environment::current().get("XDG_DATA_HOME");
    setenv("XDG_DATA_HOME", data.c_str(), 1);
    put(directory.path() / "my project/main.py", "x");
    put(directory.path() / "other/my project/main.py", "y");
    const base::Result<TrashItem> first = moveToTrash(directory.path() / "my project");
    const base::Result<TrashItem> second = moveToTrash(directory.path() / "other/my project");
    if (old)
        setenv("XDG_DATA_HOME", old->c_str(), 1);
    else
        unsetenv("XDG_DATA_HOME");
    REQUIRE(first);
    REQUIRE(second);
    CHECK_FALSE(fs::exists(directory.path() / "my project"));
    CHECK(read(data / "Trash/files/my project/main.py") == "x");
    CHECK(read(data / "Trash/files/my project.2/main.py") == "y");
    const std::string info = read(data / "Trash/info/my project.trashinfo");
    CHECK(info.starts_with("[Trash Info]\nPath=/"));
    CHECK(info.find("my%20project\nDeletionDate=") != std::string::npos);

    // Back out of it: nothing is overwritten, and the note goes.
    put(directory.path() / "taken/main.py", "z");
    CHECK(restoreFromTrash(*first, directory.path() / "taken").error().key == errors::kFolderExists);
    CHECK(read(directory.path() / "taken/main.py") == "z");
    REQUIRE(restoreFromTrash(*first, directory.path() / "new/place"));
    CHECK(read(directory.path() / "new/place/main.py") == "x");
    CHECK_FALSE(fs::exists(data / "Trash/files/my project"));
    CHECK_FALSE(fs::exists(data / "Trash/info/my project.trashinfo"));
    CHECK(read(data / "Trash/files/my project.2/main.py") == "y");
    CHECK(restoreFromTrash(*first, directory.path() / "again").error().key == errors::kTrashGone);
}
#endif

TEST_CASE("One program at a time changes a project")
{
    const test::TemporaryDirectory directory;
    const fs::path project = directory.path() / "robots";
    fs::create_directories(project);
    base::Result<std::unique_ptr<ProjectLock>> first = ProjectLock::acquire(directory.path() / "locks", project);
    REQUIRE(first);
    // The same folder by another path.
    const base::Result<std::unique_ptr<ProjectLock>> second =
        ProjectLock::acquire(directory.path() / "locks", project / "." / "../robots");
    REQUIRE_FALSE(second);
    CHECK(second.error().key == errors::kLocked);
    first->reset();
    CHECK(ProjectLock::acquire(directory.path() / "locks", project));
}
