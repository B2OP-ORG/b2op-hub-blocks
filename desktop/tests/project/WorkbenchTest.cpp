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
    bench->setText(open.id(), "main.py", "print(1)\n");
    CHECK(open.isDirty());
    CHECK(open.isFileDirty("main.py"));
    settle();
    CHECK_FALSE(open.isDirty());
    CHECK(read(*folder / "main.py") == "print(1)\n");

    SUBCASE("undo and redo")
    {
        // Typing goes together; after a pause, or sealed, it is a step of its own.
        open.history("main.py").seal();
        bench->setText(open.id(), "main.py", "print(12)\n");
        CHECK(bench->undo(open.id(), "main.py") == 7);
        CHECK(open.project().file("main.py")->content == "print(1)\n");
        CHECK(bench->undo(open.id(), "main.py").has_value());
        CHECK(open.project().file("main.py")->content.empty());
        CHECK(bench->redo(open.id(), "main.py").has_value());
        CHECK(open.project().file("main.py")->content == "print(1)\n");
    }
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
        CHECK(bench->undoSwitch(open.id(), "robot.py"));
        CHECK(open.project().file("robot.py")->content == "print(1)\n");
        CHECK(open.project().mode(*open.project().file("robot.py")) == FileMode::Python);
        CHECK(open.project().explicitMode("robot.py") == modeBefore);
        CHECK_FALSE(bench->undoSwitch(open.id(), "robot.py"));
        CHECK(bench->redoSwitch(open.id(), "robot.py"));
        CHECK(open.project().file("robot.py")->content == blocksContent + "# more\n");
        CHECK(open.project().explicitMode("robot.py") == FileMode::Blocks);
        CHECK_FALSE(bench->redoSwitch(open.id(), "robot.py"));
    }
    SUBCASE("a renamed file keeps its history, and its binding")
    {
        REQUIRE_FALSE(bench->change(open.id(), [](Project& p) {
            p.bind("00000000000A", std::string("main.py"));
            return Outcome{};
        }));
        REQUIRE_FALSE(bench->renameFile(open.id(), "main.py", "lib/robot.py"));
        CHECK(open.project().hubs[0].entry == "lib/robot.py");
        CHECK(open.history("lib/robot.py").canUndo());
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
        bench->setText(open.id(), "main.py", "print('mine')\n");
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
            // It can be undone.
            CHECK(bench->undo(open.id(), "main.py").has_value());
            CHECK(open.project().file("main.py")->content == "print('mine')\n");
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
    bench->setText(open.id(), "main.py", "a");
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
        bench->setText(open.id(), "main.py", "changed");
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
    bench->setText(open.id(), "main.py", "edited");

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
    bench->setText(open.id(), "main.py", "unsaved");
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

TEST_CASE("Undo history")
{
    UndoHistory history;
    const auto start = UndoHistory::Clock::now();
    std::string text = "ab";
    history.record("a", "ab", true, start);
    history.record("ab", "abc", true, start + 100ms);
    history.record("abc", "abcd", true, start + 5s); // a pause: a step of its own
    text = "abcd";
    CHECK(history.undo(text) == 3);
    CHECK(text == "abc");
    CHECK(history.undo(text) == 1);
    CHECK(text == "a");
    CHECK_FALSE(history.undo(text));
    CHECK(history.redo(text));
    CHECK(text == "abc");
    // Something new after undoing drops what could be redone.
    history.record("abc", "abX", false, start + 10s);
    CHECK_FALSE(history.canRedo());

    const std::optional<TextEdit> edit = diffText("x é y", "x è y");
    REQUIRE(edit);
    CHECK(edit->at == 2);
    CHECK(edit->removed == "é");
    CHECK(edit->inserted == "è");
}
