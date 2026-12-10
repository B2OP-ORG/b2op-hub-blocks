#include "ui/Dialogs.h"

#include "TestSupport.h"
#include "UiHarness.h"
#include "base/Files.h"
#include "base/Strings.h"
#include "ui/FilePicker.h"
#include "ui/Notices.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::ui;
namespace fs = std::filesystem;

namespace
{

struct Fixture
{
    Fixture()
    {
        ui.content = [this] { dialogs.draw(); };
    }
    test::UiHarness ui;
    Dialogs dialogs;
};

} // namespace

TEST_CASE("Message and confirm")
{
    Fixture f;
    int closed = 0;
    f.dialogs.message("Title", "Text", [&] { ++closed; });
    CHECK(closed == 0);
    f.ui.frames(5);
    CHECK(f.dialogs.isOpen());
    f.ui.key(ImGuiKey_Enter);
    CHECK(closed == 1);
    CHECK_FALSE(f.dialogs.isOpen());

    std::vector<bool> answers;
    const auto ask = [&] {
        f.dialogs.confirm({.title = "Sure?", .danger = true}, [&](bool yes) { answers.push_back(yes); });
        f.ui.frames(5);
    };
    ask();
    f.ui.key(ImGuiKey_Escape);
    ask();
    f.ui.key(ImGuiKey_Enter);
    CHECK(answers == std::vector{false, true});
}

TEST_CASE("Prompt checks and trims the text")
{
    Fixture f;
    std::optional<std::string> result = "unset";
    f.dialogs.prompt({.title = "Name",
                      .text = "main.py",
                      .validate = [](const std::string& s) { return s == "bad.py" ? "No" : ""; },
                      .selectStem = true},
                     [&](std::optional<std::string> text) { result = std::move(text); });
    f.ui.frames(6);
    // Only the name without the extension is selected and gets replaced.
    f.ui.type("bad");
    f.ui.key(ImGuiKey_Enter);
    CHECK(f.dialogs.isOpen());
    CHECK(result == "unset");
    f.ui.frames(5);
    REQUIRE(f.dialogs.isOpen());
    f.ui.key(ImGuiKey_Escape);
    f.ui.key(ImGuiKey_Escape);
    CHECK(result == std::nullopt);

    f.dialogs.prompt({.title = "Name", .text = ""}, [&](std::optional<std::string> text) { result = std::move(text); });
    f.ui.frames(6);
    f.ui.type("  első ");
    f.ui.key(ImGuiKey_Enter);
    CHECK(result == "első");
}

TEST_CASE("A dialog can open the next one, and dialogs cover each other")
{
    Fixture f;
    std::string log;
    f.dialogs.confirm({.title = "First"}, [&](bool) {
        log += "1";
        f.dialogs.message("Second", "", [&] { log += "2"; });
    });
    f.ui.frames(5);
    f.ui.key(ImGuiKey_Enter);
    f.ui.frames(5);
    CHECK(log == "1");
    f.ui.key(ImGuiKey_Enter);
    CHECK(log == "12");

    log.clear();
    f.dialogs.message("Below", "", [&] { log += "b"; });
    f.ui.frames(5);
    f.dialogs.message("Above", "", [&] { log += "a"; });
    f.ui.frames(5);
    f.ui.key(ImGuiKey_Escape);
    CHECK(log == "a");
    f.ui.frames(5);
    f.ui.key(ImGuiKey_Escape);
    CHECK(log == "ab");
}

TEST_CASE("Choice and list")
{
    Fixture f;
    std::string choice;
    f.dialogs.choose("Title", "", {{"a", "First"}, {"b", "Second", ButtonKind::Primary}}, "a",
                     [&](std::string value) { choice = std::move(value); });
    f.ui.frames(5);
    f.ui.key(ImGuiKey_Enter);
    CHECK(choice == "b");

    std::optional<std::string> item = "unset";
    const auto list = [&] {
        f.dialogs.list("Title", "", {{"x", "One", "", false}, {"y", "Two", "", true}},
                       [&](std::optional<std::string> value) { item = std::move(value); });
        f.ui.frames(5);
    };
    list();
    f.ui.key(ImGuiKey_Escape);
    CHECK(item == std::nullopt);
    list();
    f.ui.click({640, 400}); // the rows are in the middle of the screen
    CHECK(item.has_value());
}

TEST_CASE("The built-in file browser")
{
    const test::TemporaryDirectory directory;
    REQUIRE(base::writeFile(directory.path() / "program.py", ""));
    REQUIRE(base::writeFile(directory.path() / "Almappa" / "belső.py", ""));
    Fixture f;
    BuiltInFilePicker picker(f.dialogs, directory.path());
    std::optional<std::optional<fs::path>> answer;
    const auto pick = [&](PickRequest::Mode mode, const char* name = "") {
        answer.reset();
        picker.pick({.mode = mode, .filters = {{"Python", {"py"}}}, .folder = directory.path(), .fileName = name},
                    [&](std::optional<fs::path> path) { answer = std::move(path); });
        f.ui.frames(6);
    };

    pick(PickRequest::Mode::OpenFile);
    f.ui.key(ImGuiKey_Escape);
    f.ui.frames(3);
    REQUIRE(answer.has_value());
    CHECK_FALSE(answer->has_value());

    pick(PickRequest::Mode::SaveFile, "új.py");
    const ImVec2 save(640 + 560 / 2 - 50, 0);
    // The buttons are at the bottom of the dialog; look for the one that answers.
    for (float y = 780; y > 400 && !answer; y -= 12)
        f.ui.click({save.x, y});
    REQUIRE(answer.has_value());
    CHECK(*answer == directory.path() / base::pathFromUtf8("új.py"));
}

TEST_CASE("Notices go by themselves, errors stay")
{
    test::UiHarness ui;
    Notices notices;
    ui.content = [&] { notices.draw(); };
    notices.show(NoticeKind::Info, "info");
    notices.show(NoticeKind::Info, "info");
    notices.show(NoticeKind::Error, "error");
    CHECK(notices.count() == 2);
    ui.frames(60 * 4);
    CHECK(notices.count() == 2);
    ui.frames(60 * 2);
    CHECK(notices.count() == 1);
    ui.frames(60 * 60);
    CHECK(notices.count() == 1);
}

TEST_CASE("Progress is shown until it is let go, and can be cancelled")
{
    test::UiHarness ui;
    Notices notices;
    ui.content = [&] { notices.draw(); };
    int cancelled = 0;
    std::shared_ptr<Progress> progress = notices.startProgress("Upload");
    progress->setFraction(0.5f);
    progress->setCancel([&] {
        ++cancelled;
        progress.reset(); // at once, from inside the callback
    });
    ui.frames(3);
    CHECK_FALSE(notices.empty());
    for (float y = 790; y > 700 && cancelled == 0; y -= 8)
        ui.click({1230, y});
    CHECK(cancelled == 1);
    ui.frames(2);
    CHECK(notices.empty());
}
