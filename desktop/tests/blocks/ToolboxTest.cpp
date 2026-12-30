// The toolbox's contents: categories per board, the flyouts made when a category opens,
// the search, and the warnings of blocks a board can't run (src/blocks/toolbox.ts,
// boardFeatures.ts).

#include "BlocksTestSupport.h"
#include "blocks/Rules.h"
#include "blocks/Serialize.h"
#include "blocks/Toolbox.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

#include <algorithm>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

std::vector<std::string> ids(const std::vector<const ToolboxCategory*>& categories)
{
    std::vector<std::string> out;
    for (const ToolboxCategory* c : categories)
        out.push_back(c->separator ? "|" : c->id);
    return out;
}

bool has(const std::vector<std::string>& list, std::string_view item)
{
    return std::ranges::find(list, item) != list.end();
}

std::vector<std::string> blockTypes(const std::vector<FlyoutItem>& items)
{
    std::vector<std::string> out;
    for (const FlyoutItem& item : items)
        if (item.kind == FlyoutItem::Kind::Block)
            out.push_back(item.block.value("type", ""));
    return out;
}

const ToolboxCategory& category(const Library& library, std::string_view id)
{
    for (const ToolboxCategory& c : library.toolbox().categories)
        if (c.id == id)
            return c;
    FAIL("no category " << id);
    throw;
}

/// The B2OP hub's features (lpf2, screen, …), no free GPIOs.
const ToolboxBoard kHub{"B2OP Hub", {"lpf2", "lcd", "buttons", "imu", "rgb_led", "power", "battery", "sd", "audio", "net", "live"}, false};
/// A bare ESP32-S3 board: free GPIOs and Wi-Fi only.
const ToolboxBoard kBare{"Generic ESP32-S3", {"net", "live"}, true};

} // namespace

TEST_CASE("toolbox: categories follow the board and the advanced setting")
{
    const auto lib = test::library();
    const std::vector<std::string> all = ids(visibleCategories(*lib, true, nullptr));
    for (const char* id : {"hub", "motor", "sensor", "screen", "neopixel", "pins", "scenes", "remote", "messages", "control", "logic", "math",
                           "text", "lists", "variables", "functions"})
        CHECK_MESSAGE(has(all, id), id);
    CHECK(has(all, "|"));
    // Without advanced blocks: no screen drawing category.
    CHECK_FALSE(has(ids(visibleCategories(*lib, false, nullptr)), "screen"));

    // The hub: no pins category; NeoPixel strips on its LPF2 ports.
    const std::vector<std::string> hub = ids(visibleCategories(*lib, true, &kHub));
    CHECK(has(hub, "motor"));
    CHECK(has(hub, "scenes"));
    CHECK(has(hub, "neopixel"));
    CHECK_FALSE(has(hub, "pins"));
    // A bare board: no motors, sensors, screen or scenes; pins and NeoPixel strips on GPIOs.
    const std::vector<std::string> bare = ids(visibleCategories(*lib, true, &kBare));
    for (const char* id : {"motor", "sensor", "screen", "scenes"})
        CHECK_MESSAGE(!has(bare, id), id);
    CHECK(has(bare, "pins"));
    CHECK(has(bare, "neopixel"));
    CHECK(has(bare, "variables"));
    // A board with neither LPF2 ports nor GPIOs has no NeoPixel category.
    const ToolboxBoard none{"Nothing", {"net"}, false};
    CHECK_FALSE(has(ids(visibleCategories(*lib, true, &none)), "neopixel"));
}

TEST_CASE("toolbox: fixed categories leave out what the board can't run, and advanced blocks")
{
    const auto lib = test::library();
    Workspace ws(lib);
    const ToolboxCategory& hub = category(*lib, "hub");
    const std::vector<std::string> everything = blockTypes(flyoutContents(hub, ws, {true, nullptr, {}}));
    CHECK(has(everything, "hub_led_color"));
    CHECK(has(everything, "hub_imu_accel"));
    CHECK_FALSE(has(blockTypes(flyoutContents(hub, ws, {false, nullptr, {}})), "hub_imu_accel"));
    // The bare board has no RGB LED, no buttons, no IMU.
    const std::vector<std::string> bare = blockTypes(flyoutContents(hub, ws, {true, &kBare, {}}));
    CHECK_FALSE(has(bare, "hub_led_color"));
    CHECK_FALSE(has(bare, "hub_button_pressed"));
    // Texts given as catalog keys are in the app's language.
    const std::vector<FlyoutItem> texts = flyoutContents(category(*lib, "text"), ws, {});
    const auto print = std::ranges::find_if(texts, [](const FlyoutItem& i) { return i.block.value("type", "") == "text_print"; });
    REQUIRE(print != texts.end());
    CHECK(print->block["inputs"]["TEXT"]["shadow"]["fields"]["TEXT"].is_string());
}

TEST_CASE("toolbox: board warnings name what is missing")
{
    const auto lib = test::library();
    CHECK(missingFeatures(*lib, "motor_stop", nullptr).empty());
    CHECK(missingFeatures(*lib, "motor_stop", &kHub).empty());
    CHECK(missingFeatures(*lib, "motor_stop", &kBare) == std::vector<std::string>{"lpf2"});
    CHECK(boardWarning(*lib, "motor_stop", &kBare) == "Generic ESP32-S3 has no motor / sensor ports: this block won't work on it.");
    // One of several is enough: the colour value feeds the LED or the screen.
    CHECK(boardWarning(*lib, "color_literal", &kHub).empty());
    CHECK_FALSE(boardWarning(*lib, "color_literal", &kBare).empty());

    // In a workspace: the block gets the warning, and loses it on a board that has it.
    Workspace ws(lib);
    loadWorkspace(ws, Json::parse(R"({"blocks":{"languageVersion":0,"blocks":[{"type":"motor_stop","id":"m","x":0,"y":0}]}})"));
    ws.providers().board = kBare;
    updateWarnings(ws);
    CHECK(ws.blockById("m")->warning().find("motor / sensor ports") != std::string::npos);
    ws.providers().board = kHub;
    updateWarnings(ws);
    CHECK(ws.blockById("m")->warning().empty());
}

TEST_CASE("toolbox: variables and functions as Blockly lists them")
{
    const auto lib = test::library();
    Workspace ws(lib);
    {
        const std::vector<FlyoutItem> items = flyoutContents(category(*lib, "variables"), ws, {});
        REQUIRE(items.size() == 1);
        CHECK(items[0].kind == FlyoutItem::Kind::Button);
        CHECK(items[0].action == kCreateVariable);
        CHECK(items[0].text == lib->message("NEW_VARIABLE"));
    }
    loadWorkspace(ws, Json::parse(R"({"blocks":{"languageVersion":0,"blocks":[
        {"type":"procedures_defnoreturn","id":"f","x":0,"y":0,"extraState":{"params":[{"name":"times","id":"v-t","argId":"a"}]},
         "fields":{"NAME":"blink","a":"times"}},
        {"type":"procedures_defreturn","id":"g","x":300,"y":0,"fields":{"NAME":"Area"}},
        {"type":"procedures_defnoreturn","id":"h","x":600,"y":0,"fields":{"NAME":"beep"}}]},
        "variables":[{"name":"zeta","id":"v-z"},{"name":"Alpha","id":"v-a"},{"name":"strip","id":"v-s","type":"NeoPixel"},{"name":"times","id":"v-t"}]})"));
    // A setter and a changer of the last variable, then a getter of each, by name.
    const std::vector<FlyoutItem> vars = flyoutContents(category(*lib, "variables"), ws, {});
    CHECK(blockTypes(vars) == std::vector<std::string>{"variables_set", "math_change", "variables_get", "variables_get", "variables_get"});
    CHECK(vars[1].block["fields"]["VAR"]["name"] == "times");
    CHECK(vars[3].block["fields"]["VAR"]["name"] == "Alpha");
    CHECK(vars[4].block["fields"]["VAR"]["name"] == "times");
    CHECK(vars[5].block["fields"]["VAR"]["name"] == "zeta");
    CHECK(vars[1].block["inputs"]["VALUE"]["shadow"]["type"] == "math_number");

    const std::vector<FlyoutItem> functions = flyoutContents(category(*lib, "functions"), ws, {});
    CHECK(blockTypes(functions) == std::vector<std::string>{"procedures_defnoreturn", "procedures_defreturn", "procedures_ifreturn",
                                                             "procedures_callnoreturn", "procedures_callnoreturn", "procedures_callreturn"});
    CHECK(functions[3].block["extraState"]["name"] == "beep");
    CHECK(functions[4].block["extraState"]["name"] == "blink");
    CHECK(functions[4].block["extraState"]["params"] == Json::array({"times"}));
    CHECK(functions[5].block["extraState"]["name"] == "Area");
}

TEST_CASE("toolbox: NeoPixel blocks use a strip, scenes and remote show their hints")
{
    const auto lib = test::library();
    Workspace ws(lib);
    const ToolboxCategory& neopixel = category(*lib, "neopixel");
    std::vector<FlyoutItem> items = flyoutContents(neopixel, ws, {});
    REQUIRE(items[0].kind == FlyoutItem::Kind::Button);
    CHECK(items[0].action == kCreateStrip);
    CHECK(has(blockTypes(items), "neopixel_fill"));
    CHECK_FALSE(items[1].block.contains("fields"));
    // The hub has no GPIOs: no strip on a pin.
    CHECK_FALSE(has(blockTypes(flyoutContents(neopixel, ws, {true, &kHub, {}})), "neopixel_init_pin"));
    CHECK_FALSE(has(blockTypes(flyoutContents(neopixel, ws, {true, &kBare, {}})), "neopixel_init"));

    ws.variables().add({"zz", "v-zz", "NeoPixel"});
    ws.variables().add({"leds", "v-leds", "NeoPixel"});
    items = flyoutContents(neopixel, ws, {});
    CHECK(items[1].block["fields"]["STRIP"]["name"] == "leds");
    items = flyoutContents(neopixel, ws, {true, nullptr, "zz"});
    CHECK(items[1].block["fields"]["STRIP"]["name"] == "zz");

    // Remote (src/blocks/toolbox.ts remoteFlyout()): "Create remote name…", then a hint without any.
    items = flyoutContents(category(*lib, "remote"), ws, {});
    REQUIRE(items.size() == 2);
    CHECK(items[0].action == kCreateRemoteName);
    CHECK(items[1].text == i18n::tr("toolbox.addControlsHint"));

    // Scenes (src/blocks/toolbox.ts sceneFlyout()): "Create scene", then a hint without any.
    items = flyoutContents(category(*lib, "scenes"), ws, {});
    REQUIRE(items.size() == 2);
    CHECK(items[0].kind == FlyoutItem::Kind::Button);
    CHECK(items[0].action == kCreateScene);
    CHECK(items[1].text == i18n::tr("toolbox.makeSceneHint"));
    // With scenes: blocks set to the first scene and to the first widget each block takes.
    ws.providers().scenes = [] {
        return std::vector<SceneInfo>{{"menu", {{"title", "label"}, {"go", "button"}, {"level", "slider"}}}, {"other", {}}};
    };
    items = flyoutContents(category(*lib, "scenes"), ws, {});
    const auto block = [&](const std::string& type) -> const Json* {
        for (const FlyoutItem& item : items)
            if (item.kind == FlyoutItem::Kind::Block && item.block.value("type", "") == type)
                return &item.block;
        return nullptr;
    };
    REQUIRE(block("scene_show"));
    CHECK((*block("scene_show"))["fields"]["SCENE"] == "menu");
    REQUIRE(block("scene_set_text"));
    CHECK((*block("scene_set_text"))["fields"]["WIDGET"] == "menu.title");
    CHECK((*block("scene_set_text"))["inputs"].contains("TEXT"));
    REQUIRE(block("scene_set_value"));
    CHECK((*block("scene_set_value"))["fields"]["WIDGET"] == "menu.level");
    CHECK_FALSE(block("scene_chart_add"));
    REQUIRE(block("scene_on_event"));
    CHECK((*block("scene_on_event"))["fields"]["WIDGET"] == "menu.go");
    CHECK(block("scene_event_index"));
}

TEST_CASE("toolbox: the remote category lists the controller's names")
{
    const auto lib = test::library();
    Workspace ws(lib);
    ws.providers().remotes = [] {
        return std::vector<RemoteSymbol>{{"speed", 0, RemoteType::Int, "control"},
                                         {"light", 1, RemoteType::Bool, "control"},
                                         {"say", 2, RemoteType::Str, "control"},
                                         {"temp", 3, RemoteType::Float, "indicator"}};
    };
    const std::vector<FlyoutItem> items = flyoutContents(category(*lib, "remote"), ws, {});
    std::vector<std::string> shown;
    for (const FlyoutItem& item : items)
        shown.push_back(item.kind == FlyoutItem::Kind::Block ? item.block["type"].get<std::string>() + ":" + item.block["fields"]["NAME"].get<std::string>()
                        : item.kind == FlyoutItem::Kind::Label ? "label:" + item.text
                                                               : "button:" + item.action);
    CHECK(shown == std::vector<std::string>{"button:CREATE_REMOTE_NAME",
                                            "label:" + i18n::tr("toolbox.numberControls"),
                                            "remote_get_number:speed",
                                            "label:" + i18n::tr("toolbox.boolControls"),
                                            "remote_get_bool:light",
                                            "label:" + i18n::tr("toolbox.textControls"),
                                            "remote_get_text:say",
                                            "label:" + i18n::tr("remote.indicators"),
                                            "remote_set_indicator:temp",
                                            "label:" + i18n::tr("toolbox.setControls"),
                                            "remote_set_indicator:speed",
                                            "remote_set_indicator:light",
                                            "remote_set_indicator:say"});
    // The set blocks get a shadow of the value's kind; they load as blocks.
    CHECK(items[8].block["inputs"]["VALUE"]["shadow"]["type"] == "math_number");
    CHECK(items[11].block["inputs"]["VALUE"]["shadow"]["type"] == "logic_boolean");
    CHECK(items[12].block["inputs"]["VALUE"]["shadow"]["type"] == "text");
}

TEST_CASE("remote name fields check what the controller has")
{
    const auto lib = test::library();
    Workspace ws(lib);
    const std::vector<RemoteSymbol> remotes{{"speed", 0, RemoteType::Int, "control"},
                                            {"light", 1, RemoteType::Bool, "control"},
                                            {"temp", 2, RemoteType::Float, "indicator"}};
    Block& get = ws.newBlock("remote_get_number");
    Block& set = ws.newBlock("remote_set_indicator");
    const FieldSpec& number = *get.field("NAME")->spec();
    const FieldSpec& any = *set.field("NAME")->spec();
    const auto names = [](const std::vector<RemoteSymbol>& list) {
        std::vector<std::string> out;
        for (const RemoteSymbol& s : list)
            out.push_back(s.name);
        return out;
    };
    CHECK(names(remoteFieldSymbols(number, remotes)) == std::vector<std::string>{"speed"});
    CHECK(names(remoteFieldSymbols(any, remotes)) == std::vector<std::string>{"speed", "light", "temp"});
    CHECK(remoteNameProblem(number, "speed", remotes).empty());
    CHECK(remoteNameProblem(number, "", remotes) == i18n::tr("blockFields.remotePick.number"));
    CHECK(remoteNameProblem(number, "light", remotes) == i18n::tr("blockFields.remoteWrongKind.bool", {{"name", "light"}}));
    CHECK(remoteNameProblem(number, "gone", remotes) == i18n::tr("blockFields.remoteMissing.number", {{"name", "gone"}}));
    CHECK(remoteNameProblem(any, "temp", remotes).empty());
    CHECK(remoteNameProblem(any, "gone", remotes) == i18n::tr("blockFields.remoteMissing.any", {{"name", "gone"}}));
    // Without the controller's names nothing is said; with them, a name it lacks says so.
    get.setFieldValue("NAME", "gone");
    updateWarnings(ws);
    CHECK(get.warning().empty());
    CHECK(get.fieldText(*get.field("NAME")) == "gone");
    ws.providers().remotes = [&] { return remotes; };
    updateWarnings(ws);
    CHECK(get.warning() == i18n::tr("blockFields.remoteMissing.number", {{"name", "gone"}}));
    CHECK(get.fieldText(*get.field("NAME")) == i18n::tr("blockFields.notDefined", {{"name", "gone"}}));
    get.setFieldValue("NAME", "speed");
    updateWarnings(ws);
    CHECK(get.warning().empty());
    CHECK(get.fieldText(*get.field("NAME")) == "speed");
}

TEST_CASE("scene and widget fields check what the project has")
{
    const auto lib = test::library();
    Workspace ws(lib);
    Block& b = ws.newBlock("scene_set_text");
    const Field* widget = b.field("WIDGET");
    REQUIRE(widget);
    REQUIRE(widget->spec());
    const std::vector<SceneInfo> scenes{{"menu", {{"title", "label"}, {"go", "button"}, {"bar0", "bar"}}}};
    CHECK(sceneRefChoices(*lib, *widget->spec(), scenes) == std::vector<std::string>{"menu.title", "menu.go"});
    CHECK(sceneRefProblem(*lib, *widget->spec(), "menu.title", scenes).empty());
    CHECK(sceneRefProblem(*lib, *widget->spec(), "", scenes) == i18n::tr("blockFields.pickWidget"));
    CHECK(sceneRefProblem(*lib, *widget->spec(), "gone.title", scenes) == i18n::tr("blockFields.noScene", {{"scene", "gone"}}));
    CHECK(sceneRefProblem(*lib, *widget->spec(), "menu.nope", scenes) == i18n::tr("blockFields.noWidget", {{"scene", "menu"}, {"name", "nope"}}));
    CHECK(sceneRefProblem(*lib, *widget->spec(), "menu.bar0", scenes) ==
          i18n::tr("blockFields.wrongWidget", {{"name", "bar0"}, {"kind", i18n::tr("scene.kinds.bar")}}));
    // A widget the project doesn't have says so, also as a warning.
    ws.providers().scenes = [&] { return scenes; };
    b.setFieldValue("WIDGET", "menu.nope");
    CHECK(b.fieldText(*b.field("WIDGET")) == i18n::tr("blockFields.notDefined", {{"name", "menu.nope"}}));
    updateWarnings(ws);
    CHECK(b.warning() == i18n::tr("blockFields.noWidget", {{"scene", "menu"}, {"name", "nope"}}));
}

TEST_CASE("toolbox: the search finds blocks by their text, in English too")
{
    const auto lib = test::library();
    Workspace ws(lib);
    CHECK(searchBlocks("", ws, {}).empty());
    CHECK(searchBlocks("   ", ws, {}).empty());
    std::vector<FlyoutItem> found = searchBlocks("wait", ws, {});
    CHECK(has(blockTypes(found), "hub_wait"));
    // Each category with matches starts with its name.
    REQUIRE(!found.empty());
    CHECK(found[0].kind == FlyoutItem::Kind::Label);
    // Every word must match, in any case; the dropdowns' options count.
    found = searchBlocks("MOTOR speed", ws, {});
    CHECK(has(blockTypes(found), "motor_start_speed"));
    CHECK_FALSE(has(blockTypes(found), "motor_stop"));
    CHECK(has(blockTypes(searchBlocks("pitch", ws, {})), "hub_imu_axis"));
    // The category's name finds all of it.
    CHECK(blockTypes(searchBlocks("lists", ws, {})).size() >= 3);
    // The board's filter holds here too.
    CHECK(blockTypes(searchBlocks("motor", ws, {true, &kBare, {}})).empty());
    CHECK(searchBlocks("qwertzuiop", ws, {}).empty());

    // In Hungarian, English words find the blocks as well.
    const auto hu = test::library("hu");
    Workspace magyar(hu);
    CHECK(has(blockTypes(searchBlocks("wait", magyar, {}, lib)), "hub_wait"));
    CHECK_FALSE(has(blockTypes(searchBlocks("wait", magyar, {})), "hub_wait"));
}

TEST_CASE("toolbox: case folding for the search")
{
    CHECK(foldCase("ÁRVÍZTŰRŐ Tükörfúrógép") == "árvíztűrő tükörfúrógép");
    CHECK(foldCase("Motor A") == "motor a");
    CHECK(foldCase("ÄÖÜ ẞ €") == "äöü ẞ €");
}
