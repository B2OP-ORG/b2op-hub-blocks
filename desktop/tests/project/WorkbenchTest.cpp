#include "project/Workbench.h"

#include "TestSupport.h"
#include "base/BuildInfo.h"
#include "base/Files.h"
#include "base/Paths.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/ErrorKeys.h"

#include <doctest/doctest.h>

#include <thread>

using namespace b2op;
using namespace b2op::project;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{

struct Setup
{
    Setup()
    {
        i18n::setTranslations(
            i18n::Translations::load(base::locatePaths().value().resources.value() / "generated" / "i18n").value());
        bench = make();
    }

    std::unique_ptr<Workbench> make(const std::string& defaultWorkspace = "B2OP")
    {
        return std::make_unique<Workbench>(Workbench::Needs{.queue = queue,
                                                            .stateFile = directory.path() / "state/projects.json",
                                                            .locks = directory.path() / "state/locks",
                                                            .defaultWorkspace = directory.path() / defaultWorkspace,
                                                            .saveDelay = 0ms,
                                                            .retryDelay = 0ms,
                                                            .pollInterval = 0ms});
    }

    /// Reads and opens a folder, answering the questions with `readOnly` and `migrate`.
    OpenProject& open(const fs::path& folder, bool readOnly = false, bool migrate = false)
    {
        std::optional<base::Result<std::shared_ptr<Workbench::Opening>>> result;
        bench->read(folder, [&](auto read) { result = std::move(read); });
        REQUIRE(until([&] { return result.has_value(); }));
        REQUIRE(*result);
        opening = **result;
        return bench->adopt(*opening, readOnly, migrate);
    }

    template <class Condition>
    bool until(Condition condition)
    {
        const auto end = std::chrono::steady_clock::now() + 5s;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            bench->tick();
            queue.run();
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    /// Saves and looks at the disk until nothing is left to do.
    void settle()
    {
        for (int i = 0; i < 5; ++i)
        {
            bench->tick();
            bench->waitIdle();
            queue.run();
        }
    }

    std::string read(const fs::path& file) const { return base::readFile(file).value_or("<missing>"); }
    static void put(const fs::path& file, std::string_view content)
    {
        REQUIRE(base::writeFile(file, content));
        fs::last_write_time(file, fs::last_write_time(file) + 10s);
    }

    test::TemporaryDirectory directory;
    base::MainQueue queue;
    std::unique_ptr<Workbench> bench;
    std::shared_ptr<Workbench::Opening> opening;
};

} // namespace

TEST_CASE_FIXTURE(Setup, "A new project in the default workspace opens, and edits are saved by themselves")
{
    CHECK(bench->workspaces() == std::vector<fs::path>{realPath(directory.path() / "B2OP")});
    const base::Result<fs::path> folder = bench->createProject(bench->defaultWorkspace(), "My Robot", FileMode::Python);
    REQUIRE(folder);
    CHECK(folder->filename() == "my_robot");
    REQUIRE(bench->listing(bench->defaultWorkspace()).size() == 1);
    CHECK(bench->listing(bench->defaultWorkspace())[0].title == "My Robot");

    OpenProject& open = Setup::open(*folder);
    CHECK_FALSE(open.isReadOnly());
    CHECK_FALSE(open.isDirty());
    CHECK(bench->active() == &open);
    bench->setContent(open.id(), "main.py", "print(1)\n");
    CHECK(open.isDirty());
    CHECK(open.isFileDirty("main.py"));
    settle();
    CHECK_FALSE(open.isDirty());
    CHECK(read(*folder / "main.py") == "print(1)\n");

    SUBCASE("a switch between Python and blocks is one step to undo, also after a rename")
    {
        const std::string blocksContent = std::string(project::kBlocksHeaderPrefix) + "{}\nprint(1)\n";
        const std::optional<FileMode> modeBefore = open.project().explicitMode("main.py");
        bench->switchMode(open.id(), "main.py", FileMode::Blocks, blocksContent);
        CHECK(open.project().mode(*open.project().file("main.py")) == FileMode::Blocks);
        CHECK(open.project().file("main.py")->content == blocksContent);
        // What the block editor writes after the switch is kept for redo.
        bench->setContent(open.id(), "main.py", blocksContent + "# more\n");
        REQUIRE_FALSE(bench->renameFile(open.id(), "main.py", "robot.py"));
        CHECK(bench->history(open.id(), "robot.py")->undo());
        CHECK(open.project().file("robot.py")->content == "print(1)\n");
        CHECK(open.project().mode(*open.project().file("robot.py")) == FileMode::Python);
        CHECK(open.project().explicitMode("robot.py") == modeBefore);
        CHECK_FALSE(bench->history(open.id(), "robot.py")->undo());
        CHECK(bench->history(open.id(), "robot.py")->redo());
        CHECK(open.project().file("robot.py")->content == blocksContent + "# more\n");
        CHECK(open.project().explicitMode("robot.py") == FileMode::Blocks);
        CHECK_FALSE(bench->history(open.id(), "robot.py")->redo());
        CHECK(bench->modeSwitches(open.id(), "robot.py") == 3);
    }
    SUBCASE("a renamed file keeps its history, and its binding")
    {
        REQUIRE_FALSE(bench->change(open.id(), [](Project& p) {
            p.bind("00000000000A", std::string("main.py"));
            return Outcome{};
        }));
        const auto history = bench->history(open.id(), "main.py");
        REQUIRE_FALSE(bench->renameFile(open.id(), "main.py", "lib/robot.py"));
        CHECK(open.project().hubs[0].entry == "lib/robot.py");
        CHECK(bench->history(open.id(), "lib/robot.py") == history);
        CHECK_FALSE(bench->undoStore().find("file:" + std::to_string(open.id()) + ":main.py"));
        settle();
        CHECK_FALSE(fs::exists(*folder / "main.py"));
        CHECK(read(*folder / "lib/robot.py") == "print(1)\n");
        CHECK(bench->renameFile(open.id(), "lib/robot.py", "a:b.py")->key == errors::kNameCharacters);
    }
    SUBCASE("changes made by another program")
    {
        put(*folder / "main.py", "print('outside')\n");
        put(*folder / "extra.py", "x = 1\n");
        bench->checkDisk();
        REQUIRE(until([&] { return open.project().file("extra.py") != nullptr; }));
        CHECK(open.project().file("main.py")->content == "print('outside')\n");
        CHECK_FALSE(open.isDirty());
        fs::remove(*folder / "extra.py");
        bench->checkDisk();
        REQUIRE(until([&] { return open.project().file("extra.py") == nullptr; }));
    }
    SUBCASE("changed here and there: the user decides")
    {
        std::vector<Workbench::Conflict> asked;
        bench->onConflict = [&](const Workbench::Conflict& conflict) { asked.push_back(conflict); };
        // Edited here while another program writes the same file: the save does not overwrite
        // it, and asks.
        put(*folder / "main.py", "print('disk')\n");
        bench->setContent(open.id(), "main.py", "print('mine')\n");
        bench->checkDisk();
        REQUIRE(until([&] { return !asked.empty(); }));
        CHECK(asked[0].path == "main.py");
        CHECK_FALSE(asked[0].removed);

        SUBCASE("keep mine")
        {
            bench->resolve(asked[0], Workbench::Resolution::KeepMine);
            settle();
            CHECK(read(*folder / "main.py") == "print('mine')\n");
        }
        SUBCASE("take the disk's")
        {
            bench->resolve(asked[0], Workbench::Resolution::TakeDisk);
            CHECK(open.project().file("main.py")->content == "print('disk')\n");
        }
        SUBCASE("keep both")
        {
            bench->resolve(asked[0], Workbench::Resolution::KeepBoth);
            settle();
            CHECK(read(*folder / "main.py") == "print('mine')\n");
            CHECK(read(*folder / "main_1.py") == "print('disk')\n");
        }
        settle();
        CHECK(asked.size() == 1);
    }
}

TEST_CASE_FIXTURE(Setup, "Saving waits until changes stop, and goes on after a failure")
{
    const fs::path folder = *bench->createProject(bench->defaultWorkspace(), "Robot", FileMode::Python);
    OpenProject& open = Setup::open(folder);
    bench->setContent(open.id(), "main.py", "a");
    REQUIRE(bench->nextWake());
#ifndef _WIN32
    fs::permissions(folder, fs::perms::owner_read | fs::perms::owner_exec);
    fs::permissions(folder / "main.py", fs::perms::owner_read);
    std::vector<std::string> notes;
    bench->onNote = [&](int, const std::string& text) { notes.push_back(text); };
    settle();
    const bool writable = !open.saveError();
    fs::permissions(folder, fs::perms::owner_all);
    fs::permissions(folder / "main.py", fs::perms::owner_read | fs::perms::owner_write);
    if (writable)
        return; // running as root
    CHECK(open.isDirty());
    CHECK(notes.size() == 1);
    CHECK(bench->unsaved().size() == 1);
    settle();
    CHECK_FALSE(open.saveError());
    CHECK_FALSE(open.isDirty());
#endif
    settle();
    CHECK(read(folder / "main.py") == "a");
}

TEST_CASE_FIXTURE(Setup, "Versions and locks decide whether a project may be changed")
{
    const fs::path folder = *bench->createProject(bench->defaultWorkspace(), "Robot", FileMode::Python);
    const std::string manifest = read(folder / "b2op-project.json");
    const auto withVersion = [&](const std::string& version) {
        std::string text = manifest;
        const std::size_t at = text.find(std::string(base::appVersion()));
        text.replace(at, base::appVersion().size(), version);
        put(folder / "b2op-project.json", text);
    };

    SUBCASE("newer: read-only, never written")
    {
        withVersion("99.0.0");
        OpenProject& open = Setup::open(folder);
        CHECK(opening->compat == Compat::Newer);
        CHECK(open.isReadOnly());
        bench->setContent(open.id(), "main.py", "changed");
        CHECK(open.project().file("main.py")->content.empty());
        CHECK(bench->change(open.id(), [](Project&) { return Outcome{}; }));
    }
    SUBCASE("older: migrated after asking")
    {
        withVersion("0.1.0");
        OpenProject& open = Setup::open(folder, false, true);
        CHECK(opening->compat == Compat::Older);
        CHECK_FALSE(open.isReadOnly());
        settle();
        CHECK(read(folder / "b2op-project.json").find(std::string(base::appVersion())) != std::string::npos);
    }
    SUBCASE("older, not migrated: read-only")
    {
        withVersion("0.1.0");
        CHECK(Setup::open(folder).isReadOnly());
    }
    SUBCASE("held by another program")
    {
        base::Result<std::unique_ptr<ProjectLock>> other = ProjectLock::acquire(directory.path() / "state/locks", folder);
        REQUIRE(other);
        OpenProject& open = Setup::open(folder);
        CHECK_FALSE(opening->lock);
        CHECK(open.isReadOnly());
        // Not changed here, so changes on disk come in all the same.
        put(folder / "main.py", "from the other one");
        bench->checkDisk();
        CHECK(until([&] { return open.project().file("main.py")->content == "from the other one"; }));
    }
}

TEST_CASE_FIXTURE(Setup, "A plain folder gets a manifest with an id")
{
    const fs::path folder = directory.path() / "plain";
    put(folder / "main.py", "print(1)");
    OpenProject& open = Setup::open(folder);
    CHECK(open.isDirty());
    settle();
    const base::Result<FolderRead> back = readProjectFolder(folder);
    REQUIRE(back);
    CHECK_FALSE(back->imported.newId);
    CHECK(back->imported.project.id == open.project().id);
    CHECK(read(folder / "main.py") == "print(1)");
    // Not in a workspace, but remembered.
    CHECK_FALSE(bench->workspaceOf(open.folder()));
    REQUIRE_FALSE(bench->recent().empty());
    CHECK(bench->recent()[0].folder == realPath(folder));
}

TEST_CASE_FIXTURE(Setup, "Whole projects: rename, copy, move, delete")
{
    const fs::path workspace = bench->defaultWorkspace();
    const fs::path other = directory.path() / "Other ő";
    bench->addWorkspace(other);
    const fs::path folder = *bench->createProject(workspace, "Robot", FileMode::Blocks);
    OpenProject& open = Setup::open(folder);
    const std::string id = open.project().id;
    bench->setContent(open.id(), "main.py", "edited");

    SUBCASE("the folder follows the title, and the open project goes along")
    {
        const base::Result<fs::path> renamed = bench->renameProject(folder, "Big Robot");
        REQUIRE(renamed);
        CHECK(renamed->filename() == "big_robot");
        CHECK_FALSE(fs::exists(folder));
        CHECK(open.folder() == *renamed);
        CHECK(open.project().title == "Big Robot");
        settle();
        CHECK(read(*renamed / "main.py") == "edited");
        CHECK(readProjectFolder(*renamed)->imported.project.title == "Big Robot");
        // The lock moved along.
        CHECK_FALSE(ProjectLock::acquire(directory.path() / "state/locks", *renamed));
        CHECK(ProjectLock::acquire(directory.path() / "state/locks", folder));
    }
    SUBCASE("a copy has a new id and what was there a moment ago")
    {
        const base::Result<fs::path> copy = bench->copyProject(folder, workspace, false);
        REQUIRE(copy);
        CHECK(copy->filename() == "robot_copy");
        const FolderRead read = *readProjectFolder(*copy);
        CHECK(read.imported.project.title == "Robot copy");
        CHECK(read.imported.project.id != id);
        CHECK(read.imported.project.file("main.py")->content == "edited");
    }
    SUBCASE("moved to another workspace, it keeps its id")
    {
        const base::Result<fs::path> moved = bench->moveProject(folder, other);
        REQUIRE(moved);
        CHECK(moved->parent_path() == realPath(other));
        CHECK(open.folder() == *moved);
        CHECK(readProjectFolder(*moved)->imported.project.id == id);
        CHECK(bench->listing(other).size() == 1);
        CHECK(bench->listing(workspace).empty());
    }
    SUBCASE("deleted for good")
    {
        REQUIRE(bench->deleteProject(folder, true));
        CHECK_FALSE(fs::exists(folder));
        CHECK(bench->projects().empty());
    }
}

TEST_CASE_FIXTURE(Setup, "What was open and where comes back next time")
{
    const fs::path other = directory.path() / "Other";
    bench->addWorkspace(other);
    const fs::path folder = *bench->createProject(other, "Robot", FileMode::Python);
    OpenProject& open = Setup::open(folder);
    bench->setContent(open.id(), "main.py", "unsaved");
    bench.reset(); // saves on the way out
    CHECK(read(folder / "main.py") == "unsaved");

    bench = make();
    CHECK(bench->workspaces().size() == 2);
    CHECK(bench->lastOpen() == std::vector<fs::path>{realPath(folder)});
    REQUIRE(bench->recent().size() == 1);
    CHECK(bench->recent()[0].title == "Robot");
    bench->removeWorkspace(other);
    CHECK(bench->workspaces().size() == 1);
}

TEST_CASE_FIXTURE(Setup, "The default workspace can change, and leave the list")
{
    const fs::path first = realPath(directory.path() / "B2OP");
    const fs::path second = directory.path() / "Robots";
    fs::create_directories(second);
    const fs::path project = *bench->createProject(first, "Robot", FileMode::Python);

    // The old one stays in the list, with its projects; new ones go to the new one.
    bench->setDefaultWorkspace(second);
    CHECK(bench->defaultWorkspace() == realPath(second));
    CHECK(bench->isDefaultWorkspace(second));
    CHECK(bench->workspaces() == std::vector<fs::path>{first, realPath(second)});
    CHECK(fs::exists(project));

    SUBCASE("removed from the list, it stays away next time")
    {
        bench->removeWorkspace(second);
        CHECK(bench->workspaces() == std::vector<fs::path>{first});
        bench = make("Robots");
        CHECK(bench->workspaces() == std::vector<fs::path>{first});
        CHECK(bench->isDefaultWorkspace(second));

        // A project put into it brings it back.
        REQUIRE(bench->createProject(bench->defaultWorkspace(), "Arm", FileMode::Python));
        CHECK(bench->workspaces() == std::vector<fs::path>{first, realPath(second)});
    }
    SUBCASE("changed while the program was not running, the new one is shown")
    {
        bench.reset();
        bench = make("Elsewhere");
        CHECK(bench->workspaces() ==
              std::vector<fs::path>{first, realPath(second), realPath(directory.path() / "Elsewhere")});
    }
    SUBCASE("the first default can leave the list too")
    {
        bench->removeWorkspace(first);
        CHECK(bench->workspaces() == std::vector<fs::path>{realPath(second)});
    }
}

#ifndef _WIN32 // the recycle bin of the system is no place for tests
TEST_CASE_FIXTURE(Setup, "Files and folders: deleted to the trash, renamed, added, and all of it undone")
{
    const fs::path folder = *bench->createProject(bench->defaultWorkspace(), "Robot", FileMode::Python);
    REQUIRE(base::writeFile(folder / "main.py", "print(1)\n"));
    REQUIRE(base::writeFile(folder / "lib/a.py", "A = 1\n"));
    REQUIRE(base::writeFile(folder / "lib/sub/b.py", "B = 1\n"));
    REQUIRE(base::writeFile(folder / "lib/data.bin", std::string("\xff\x00\xfe", 3))); // not a project file
    OpenProject& open = Setup::open(folder);
    const int id = open.id();
    const std::shared_ptr<undo::Scope> scope = bench->fileActions();
    const auto content = [&](const std::string& path) {
        const ProjectFile* file = open.project().file(path);
        return file ? file->content : std::string("<none>");
    };
    std::vector<std::string> notes;
    bench->onNote = [&](int, const std::string& text) { notes.push_back(text); };

    SUBCASE("a deleted file comes back with its content, mode, binding and undo steps")
    {
        REQUIRE_FALSE(bench->change(id, [](Project& p) {
            p.bind("00000000000A", std::string("main.py"));
            return Outcome{};
        }));
        bench->switchMode(id, "main.py", FileMode::Blocks, "x = 1\n");
        const auto history = bench->history(id, "main.py");
        // Not saved yet: the trash gets it all the same.
        REQUIRE(bench->trashEntry(id, "main.py"));
        CHECK_FALSE(open.project().file("main.py"));
        CHECK_FALSE(fs::exists(folder / "main.py"));
        settle();
        CHECK_FALSE(open.isDirty());
        CHECK_FALSE(open.project().file("main.py"));

        REQUIRE(scope->undo());
        CHECK(content("main.py") == "x = 1\n");
        CHECK(read(folder / "main.py") == "x = 1\n");
        CHECK(open.project().explicitMode("main.py") == FileMode::Blocks);
        CHECK(open.project().hubs[0].entry == "main.py");
        CHECK(bench->history(id, "main.py") == history);
        CHECK(history->undo());
        CHECK(content("main.py") == "print(1)\n");
        settle();
        CHECK(read(folder / "main.py") == "print(1)\n");

        REQUIRE(scope->redo());
        CHECK_FALSE(fs::exists(folder / "main.py"));
        REQUIRE(scope->undo());
        CHECK(content("main.py") == "print(1)\n");
        CHECK(notes.empty());
    }
    SUBCASE("a folder goes and comes back whole, also what is not part of the project")
    {
        REQUIRE(bench->trashEntry(id, "lib"));
        CHECK_FALSE(fs::exists(folder / "lib"));
        settle();
        CHECK(open.project().folders.empty());
        REQUIRE(scope->undo());
        CHECK(content("lib/a.py") == "A = 1\n");
        CHECK(content("lib/sub/b.py") == "B = 1\n");
        CHECK(open.project().folders == std::vector<std::string>{"lib", "lib/sub"});
        CHECK(fs::exists(folder / "lib/data.bin"));
        settle();
        CHECK_FALSE(open.isDirty());
        CHECK(read(folder / "lib/sub/b.py") == "B = 1\n");
    }
    SUBCASE("the trash was emptied: the content is still here")
    {
        REQUIRE(bench->trashEntry(id, "lib"));
        fs::remove_all(fs::path(*base::Environment::current().get("XDG_DATA_HOME")) / "Trash");
        REQUIRE(scope->undo());
        settle();
        CHECK(read(folder / "lib/a.py") == "A = 1\n");
        CHECK_FALSE(fs::exists(folder / "lib/data.bin"));
    }
    SUBCASE("a name that is taken again is never overwritten")
    {
        REQUIRE(bench->trashEntry(id, "main.py"));
        put(folder / "main.py", "other\n");
        CHECK(scope->undo());
        CHECK(notes.size() == 1);
        CHECK(read(folder / "main.py") == "other\n");
        // Free again: the step is still there.
        fs::remove(folder / "main.py");
        CHECK(scope->undo());
        CHECK(read(folder / "main.py") == "print(1)\n");
    }
    SUBCASE("renaming is undone, with the folders and the texts that came with it")
    {
        std::string moved = "main.py";
        bench->onFilesMoved = [&](int, const auto& move) { moved = move(moved); };
        REQUIRE_FALSE(bench->renameFile(id, "main.py", "new/deep/robot.py"));
        CHECK(moved == "new/deep/robot.py");
        bench->changeWithRename(id, "lib/a.py", [](const std::string& text, undo::Direction direction) {
            return direction == undo::Direction::Forward ? text + "#robot\n" : text.substr(0, text.find('#'));
        });
        CHECK(content("lib/a.py") == "A = 1\n#robot\n");
        settle();
        REQUIRE(scope->undo());
        CHECK(moved == "main.py");
        CHECK(content("main.py") == "print(1)\n");
        CHECK(content("lib/a.py") == "A = 1\n");
        settle();
        CHECK_FALSE(fs::exists(folder / "new"));
        REQUIRE(scope->redo());
        CHECK(content("new/deep/robot.py") == "print(1)\n");
        CHECK(content("lib/a.py") == "A = 1\n#robot\n");
        REQUIRE_FALSE(bench->renameFolder(id, "lib", "tools"));
        CHECK(content("tools/sub/b.py") == "B = 1\n");
        REQUIRE(scope->undo());
        CHECK(content("lib/sub/b.py") == "B = 1\n");
        CHECK_FALSE(open.project().file("tools/a.py"));
        CHECK(open.project().folders == std::vector<std::string>{"lib", "lib/sub", "new", "new/deep"});
    }
    SUBCASE("added files go to the trash, replaced ones get their content back")
    {
        REQUIRE_FALSE(bench->add(id, [](Project& p) {
            mergeFiles(p, {{"main.py", "print(2)\n"}, {"pics/one.py", "1"}, {"two.py", "2"}}, true);
            return Outcome{};
        }));
        settle();
        CHECK(read(folder / "main.py") == "print(2)\n");
        bench->setContent(id, "two.py", "edited");
        REQUIRE(scope->undo());
        CHECK(content("main.py") == "print(1)\n");
        CHECK_FALSE(open.project().file("two.py"));
        settle();
        CHECK_FALSE(fs::exists(folder / "pics"));
        CHECK(read(folder / "main.py") == "print(1)\n");
        REQUIRE(scope->redo());
        CHECK(content("two.py") == "edited");
        CHECK(content("pics/one.py") == "1");
        CHECK(content("main.py") == "print(2)\n");
    }
    SUBCASE("deleted for good there is no step, and older ones about the file are dropped")
    {
        REQUIRE_FALSE(bench->renameFile(id, "main.py", "robot.py"));
        bench->deleteFile(id, "robot.py");
        CHECK(scope->undo());
        CHECK(notes.size() == 1);
        CHECK_FALSE(scope->canUndo());
        settle();
        CHECK_FALSE(fs::exists(folder / "robot.py"));
    }
    SUBCASE("another program has just changed it: nothing is deleted")
    {
        std::vector<Workbench::Conflict> asked;
        bench->onConflict = [&](const Workbench::Conflict& conflict) { asked.push_back(conflict); };
        put(folder / "main.py", "theirs\n");
        bench->setContent(id, "main.py", "mine\n");
        CHECK(bench->trashEntry(id, "main.py").error().key == errors::kChangedOnDisk);
        CHECK(asked.size() == 1);
        CHECK(content("main.py") == "mine\n");
        CHECK(read(folder / "main.py") == "theirs\n");
    }
    SUBCASE("closing the project ends its steps")
    {
        REQUIRE(bench->trashEntry(id, "main.py"));
        bench->close(id);
        CHECK_FALSE(scope->canUndo());
    }
}

TEST_CASE_FIXTURE(Setup, "Whole projects are deleted, created, renamed and moved back and forth")
{
    const fs::path workspace = bench->defaultWorkspace();
    const fs::path other = directory.path() / "Other";
    bench->addWorkspace(other);
    const std::shared_ptr<undo::Scope> scope = bench->projectActions();
    const fs::path folder = *bench->createProject(workspace, "Robot", FileMode::Python);

    SUBCASE("deleted while it is open and not saved")
    {
        OpenProject& open = Setup::open(folder);
        bench->setContent(open.id(), "main.py", "edited");
        REQUIRE(bench->deleteProject(folder, false));
        CHECK(bench->projects().empty());
        CHECK_FALSE(fs::exists(folder));
        CHECK(bench->listing(workspace).empty());
        REQUIRE(scope->undo());
        CHECK(read(folder / "main.py") == "edited");
        CHECK(bench->listing(workspace).size() == 1);
        // Before that it was created.
        REQUIRE(scope->undo());
        CHECK_FALSE(fs::exists(folder));
        CHECK_FALSE(scope->canUndo());
        REQUIRE(scope->redo());
        CHECK(read(folder / "main.py") == "edited");
        REQUIRE(scope->redo());
        CHECK_FALSE(fs::exists(folder));
    }
    SUBCASE("renamed in another view: the steps here still find it")
    {
        const auto files = bench->fileActions();
        const fs::path renamed = *bench->renameProject(folder, "Big Robot", files);
        const fs::path moved = *bench->moveProject(renamed, other);
        CHECK(moved.parent_path() == realPath(other));
        REQUIRE(files->undo()); // the name, where it is now
        CHECK(describeProject(realPath(other) / "robot").title == "Robot");
        CHECK_FALSE(fs::exists(moved));
        REQUIRE(scope->undo()); // the move, under its name of now
        CHECK(describeProject(folder).title == "Robot");
        CHECK_FALSE(fs::exists(renamed));
        REQUIRE(scope->undo()); // that it was created
        CHECK_FALSE(fs::exists(folder));
        CHECK(bench->listing(other).empty());
    }
    SUBCASE("a project outside of the workspaces is listed again")
    {
        const fs::path outside = directory.path() / "elsewhere/plain";
        REQUIRE(base::writeFile(outside / "main.py", "x = 1\n"));
        Setup::open(outside);
        settle();
        const std::size_t recent = bench->recent().size();
        REQUIRE(bench->deleteProject(outside, false));
        CHECK(bench->recent().size() == recent - 1);
        REQUIRE(scope->undo());
        CHECK(bench->recent().size() == recent);
        CHECK(read(outside / "main.py") == "x = 1\n");
        const fs::path moved = *bench->moveProject(outside, other);
        REQUIRE(scope->undo());
        CHECK_FALSE(fs::exists(moved));
        CHECK(bench->recent().size() == recent);
    }
    SUBCASE("deleted for good there is nothing to undo but what was before")
    {
        REQUIRE(bench->deleteProject(folder, true));
        std::string note;
        bench->onNote = [&](int, const std::string& text) { note = text; };
        CHECK(scope->undo());
        CHECK_FALSE(note.empty());
        CHECK_FALSE(scope->canUndo());
    }
}
#endif

TEST_CASE_FIXTURE(Setup, "Temporary projects are only in memory")
{
    const fs::path folder = bench->createProject(directory.path() / "B2OP", "Robot", FileMode::Python).value();
    const int real = open(folder).id();
    bench->setActive(real);
    const auto temporary = [](const std::string& code) {
        Project project = newProject("Example", FileMode::Python);
        project.id = "temporary";
        project.files.front().content = code;
        return project;
    };
    const int first = bench->openTemporary(temporary("print(1)"));
    REQUIRE(bench->find(first));
    CHECK(bench->find(first)->isTemporary());
    CHECK(bench->find(first)->isReadOnly());
    CHECK_FALSE(bench->find(real)->isTemporary());
    // It is in no list, is never the one in use, and there is nothing to save.
    CHECK(bench->projects().size() == 1);
    CHECK(bench->unsaved().empty());
    bench->setActive(first);
    CHECK(bench->active() == bench->find(real));
    CHECK(bench->findByFolder({}) == nullptr);

    // The same one again gets the new files.
    CHECK(bench->openTemporary(temporary("print(2)")) == first);
    CHECK(bench->find(first)->project().files.front().content == "print(2)");
    bench->tick();
    CHECK(bench->unsaved().empty());
}
