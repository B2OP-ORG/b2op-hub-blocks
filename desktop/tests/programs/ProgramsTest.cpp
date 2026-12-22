// Blocks programs in projects: scenes and remote names from project files, and a blocks file
// made again.

#include "programs/Programs.h"

#include "blocks/Serialize.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

#include <filesystem>

using namespace b2op;

namespace
{

std::shared_ptr<const blocks::Library> library()
{
    static const auto lib = [] {
        i18n::setTranslations(i18n::Translations::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
        return blocks::Library::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "blocks", "en").value();
    }();
    return lib;
}

project::Project withFiles(std::vector<project::ProjectFile> files)
{
    project::Project p;
    p.files = std::move(files);
    return p;
}

const std::string kScene = R"(# __scene__: {"format":"b2op-scene","version":1,"bg":"#000000","widgets":[)"
                           R"({"uid":"a","kind":"label","name":"title","x":0,"y":0,"w":10,"h":10},)"
                           R"({"uid":"b","kind":"from_the_future","name":"odd"},)"
                           R"({"uid":"c","kind":"button","name":"ok"}]})"
                           "\nimport lvgl as lv\n";

} // namespace

TEST_CASE("scenes come from scene files, by module")
{
    const auto scenes = programs::projectScenes(withFiles({
        {"screens/Menu.PY", kScene},
        {"about.py", kScene},
        {"broken.py", "# __scene__: {not json\n"},
        {"newer.py", R"(# __scene__: {"format":"b2op-scene","version":2,"widgets":[]})"},
        {"plain.py", "print(1)\n"},
        {"notes.txt", kScene},
    }));
    REQUIRE(scenes.size() == 2);
    CHECK(scenes[0].module == "about");
    CHECK(scenes[1].module == "screens.Menu");
    // Widgets of kinds this version doesn't know are left out, as in the web app.
    REQUIRE(scenes[0].widgets.size() == 2);
    CHECK(scenes[0].widgets[0] == blocks::SceneWidgetInfo{"title", "label"});
    CHECK(scenes[0].widgets[1] == blocks::SceneWidgetInfo{"ok", "button"});
}

TEST_CASE("remote names come from .remote files")
{
    const std::string layout = R"({"format":"b2op-remote","version":1,"widgets":[)"
                               R"({"uid":"1","kind":"slider","name":"speed","id":0},)"
                               R"({"uid":"2","kind":"slider","name":"ratio","id":1,"valueType":"float"},)"
                               R"({"uid":"3","kind":"joystick","name":"stick","id":4},)"
                               R"({"uid":"4","kind":"joystick","name":"pad","id":8,"idY":20},)"
                               R"({"uid":"5","kind":"display","name":"temp","id":10},)"
                               R"({"uid":"6","kind":"display","name":"msg","id":11,"valueType":"str"},)"
                               R"({"uid":"7","kind":"gauge","name":"level","id":12,"valueType":"int"},)"
                               R"({"uid":"8","kind":"led","name":"lamp","id":13},)"
                               R"({"uid":"9","kind":"text_input","name":"word","id":14},)"
                               R"({"uid":"10","kind":"button","name":"go","id":15}]})";
    const auto symbols = programs::projectSymbols(withFiles({{"controller.remote", layout}, {"empty.REMOTE", "  \n"}, {"bad.remote", "{"}}));
    using blocks::RemoteType;
    const std::vector<blocks::RemoteSymbol> expected = {
        {"speed", 0, RemoteType::Int, "control"},     {"ratio", 1, RemoteType::Float, "control"},  {"stick_x", 4, RemoteType::Int, "control"},
        {"stick_y", 5, RemoteType::Int, "control"},   {"pad_x", 8, RemoteType::Int, "control"},    {"pad_y", 20, RemoteType::Int, "control"},
        {"temp", 10, RemoteType::Float, "indicator"}, {"msg", 11, RemoteType::Str, "indicator"},   {"level", 12, RemoteType::Int, "indicator"},
        {"lamp", 13, RemoteType::Bool, "indicator"},  {"word", 14, RemoteType::Str, "control"},    {"go", 15, RemoteType::Bool, "control"},
    };
    CHECK(symbols == expected);
}

TEST_CASE("a blocks file gets the Python of its blocks")
{
    const std::string content =
        R"(# __blocks__: {"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","id":"h","x":40,"y":40,)"
        R"("inputs":{"DO":{"block":{"type":"scene_show","id":"s","fields":{"SCENE":"menu"}}}}}]}})"
        "\nold python\n";
    blocks::CodegenContext context;
    auto without = programs::regenerate(content, context, library());
    REQUIRE(without.has_value());
    CHECK(without->ends_with("\npass  # scene \"menu\" not found\n"));
    context.scenes.push_back({"menu", {}});
    auto with = programs::regenerate(content, context, library());
    REQUIRE(with.has_value());
    CHECK(with->ends_with("\nimport lvgl as lv\nimport menu\n\nmenu.show()\n"));
    // Made again from its own result, nothing changes.
    CHECK(programs::regenerate(*with, context, library()).value() == *with);
    // The header is the workspace as Blockly saves it.
    CHECK(with->starts_with(R"(# __blocks__: {"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","id":"h","x":40,"y":40,)"));

    CHECK_FALSE(programs::regenerate("print(1)\n", context, library()).has_value());
}

TEST_CASE("scene modules come from paths")
{
    CHECK(programs::moduleOfPath("menu.py") == "menu");
    CHECK(programs::moduleOfPath("scenes/menu.Py") == "scenes.menu");
}
