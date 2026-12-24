// Keyboard and gamepad for the remote controller: what the assigned inputs do to the controls,
// and where the assignments are kept.

#include "remote/Inputs.h"

#include "TestSupport.h"
#include "base/Files.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::remote;

namespace
{

struct Setup
{
    Setup()
    {
        const auto add = [&](const char* kind, Json extra = Json::object()) {
            Widget w = makeWidget(kind, 0, 0, layoutSymbols(layout, kDefaultFile));
            w.json.update(extra);
            layout.widgets.push_back(w);
            return w.uid();
        };
        go = add("button");          // go
        light = add("switch");       // light
        speed = add("slider", {{"springBack", true}, {"min", -100}, {"max", 100}, {"initial", 0}});
        stick = add("joystick");     // stick_x, stick_y
        assignments[go] = {{"key", "Space"}, {"pad", "GamepadFaceDown"}};
        assignments[light] = {{"key", "L"}};
        assignments[speed] = {{"less", "S"}, {"more", "W"}, {"axis", "GamepadR2"}};
        assignments[stick] = {{"keys", "xy"}, {"up", "UpArrow"}, {"down", "DownArrow"}, {"left", "LeftArrow"}, {"right", "RightArrow"}, {"stick", "left"}};
    }

    /// One frame with these inputs down (or at a level), then the changes applied to `values`.
    std::vector<std::string> frame(std::map<std::string, float> down, double at, bool active = true)
    {
        const InputLevel level = [&](std::string_view name) {
            const auto it = down.find(std::string(name));
            return it == down.end() ? 0.0f : it->second;
        };
        std::vector<std::string> out;
        for (const InputMapper::Change& c : mapper.update(layout, assignments, level, active, at, &values))
        {
            values[c.name] = c.value;
            out.push_back(c.name + "=" + c.value.dump() + (c.merge ? "~" : ""));
        }
        return out;
    }

    Layout layout = emptyLayout();
    Assignments assignments;
    std::string go, light, speed, stick;
    InputMapper mapper;
    std::map<std::string, Json> values{{"go", false}, {"light", false}, {"speed", 0}, {"stick_x", 0}, {"stick_y", 0}};
};

using List = std::vector<std::string>;

} // namespace

TEST_CASE_FIXTURE(Setup, "buttons follow their key or gamepad button, switches toggle on a press")
{
    CHECK(frame({}, 0).empty());
    CHECK(frame({{"Space", 1}}, 0.1) == List{"go=true"});
    CHECK(frame({{"Space", 1}}, 0.2).empty());
    CHECK(frame({{"Space", 1}, {"GamepadFaceDown", 1}}, 0.3).empty());
    CHECK(frame({{"GamepadFaceDown", 1}}, 0.4).empty());
    CHECK(frame({}, 0.5) == List{"go=false"});
    CHECK(frame({{"L", 1}}, 0.6) == List{"light=true"});
    CHECK(frame({{"L", 1}}, 0.7).empty());
    CHECK(frame({}, 0.8).empty());
    CHECK(frame({{"L", 1}}, 0.9) == List{"light=false"});
    // A half pressed trigger is no press yet.
    assignments[go]["pad"] = "GamepadL2";
    CHECK(frame({{"GamepadL2", 0.3f}}, 1.0).empty());
    CHECK(frame({{"GamepadL2", 0.8f}}, 1.1) == List{"go=true"});
}

TEST_CASE_FIXTURE(Setup, "inputs count only while active: letting go of the focus releases what is held")
{
    CHECK(frame({{"Space", 1}, {"W", 1}, {"RightArrow", 1}}, 0) == List{"go=true", "speed=1", "stick_x=100~", "stick_y=0~"});
    CHECK(frame({{"Space", 1}, {"W", 1}, {"RightArrow", 1}}, 0.1, false) == List{"go=false", "speed=0", "stick_x=0", "stick_y=0"});
    CHECK(frame({{"Space", 1}}, 0.2, false).empty());
}

TEST_CASE_FIXTURE(Setup, "slider keys step and repeat while held; a spring-back slider returns on release")
{
    CHECK(frame({{"W", 1}}, 0) == List{"speed=1"});
    CHECK(mapper.repeating());
    CHECK(frame({{"W", 1}}, 0.2).empty());
    CHECK(frame({{"W", 1}}, 0.31) == List{"speed=2~"});
    CHECK(frame({{"W", 1}}, 0.37) == List{"speed=3~"});
    CHECK(frame({{"W", 1}}, 0.38).empty());
    CHECK(frame({}, 0.4) == List{"speed=0"});
    CHECK_FALSE(mapper.repeating());
    // Both keys: nothing moves. Without spring-back the slider stays.
    CHECK(frame({{"W", 1}, {"S", 1}}, 0.5).empty());
    assignments[speed]["padLess"] = "GamepadDpadLeft";
    layout.find(speed)->json["springBack"] = false;
    CHECK(frame({{"GamepadDpadLeft", 1}}, 0.6) == List{"speed=-1"});
    CHECK(frame({}, 0.7).empty());
    CHECK(values["speed"] == -1);
}

TEST_CASE_FIXTURE(Setup, "a slider's axis moves it from its start value towards max or min")
{
    // A trigger: 0..1 is start..max.
    CHECK(frame({{"GamepadR2", 0.5f}}, 0) == List{"speed=50~"});
    CHECK(frame({{"GamepadR2", 0.501f}}, 0.1).empty());
    CHECK(frame({{"GamepadR2", 1}}, 0.2) == List{"speed=100~"});
    CHECK(frame({}, 0.3) == List{"speed=0"});
    // A stick: both ways; at rest it leaves what the pointer did alone.
    assignments[speed]["axis"] = "GamepadRStickY";
    values["speed"] = 30;
    CHECK(frame({}, 0.4).empty());
    CHECK(values["speed"] == 30);
    CHECK(frame({{"GamepadRStickDown", 0.25f}}, 0.5) == List{"speed=-25~"});
    CHECK(frame({{"GamepadRStickUp", 1}}, 0.6) == List{"speed=100~"});
}

TEST_CASE_FIXTURE(Setup, "joysticks follow four keys, two of one axis, or a stick, within their circle")
{
    CHECK(frame({{"UpArrow", 1}, {"RightArrow", 1}}, 0) == List{"stick_x=71~", "stick_y=71~"});
    CHECK(frame({{"UpArrow", 1}}, 0.1) == List{"stick_x=0~", "stick_y=100~"});
    CHECK(frame({}, 0.2) == List{"stick_x=0", "stick_y=0"});
    // Keys come first; without them the stick.
    CHECK(frame({{"GamepadLStickLeft", 0.5f}, {"GamepadLStickDown", 0.5f}}, 0.3) == List{"stick_x=-50~", "stick_y=-50~"});
    CHECK(frame({{"GamepadLStickLeft", 0.5f}, {"DownArrow", 1}}, 0.4) == List{"stick_x=0~", "stick_y=-100~"});
    CHECK(frame({}, 0.5) == List{"stick_x=0", "stick_y=0"});
    // Two keys drive one axis; the others are left out.
    assignments[stick]["keys"] = "x";
    CHECK(frame({{"UpArrow", 1}}, 0.6).empty());
    CHECK(frame({{"LeftArrow", 1}}, 0.7) == List{"stick_x=-100~", "stick_y=0~"});
}

TEST_CASE_FIXTURE(Setup, "keys in use: by slot kinds, and twice")
{
    CHECK(keySlots(*layout.find(stick), assignments[stick]) == List{"up", "down", "left", "right"});
    assignments[stick]["keys"] = "y";
    CHECK(keySlots(*layout.find(stick), assignments[stick]) == List{"down", "up"});
    assignments[light]["key"] = "Space";
    const auto keys = assignedKeys(layout, assignments);
    CHECK(keys.at("Space") == List{go, light});
    CHECK(keys.at("UpArrow") == List{stick});
    // Left and right are not in use with two keys up and down.
    CHECK_FALSE(keys.contains("LeftArrow"));
}

TEST_CASE("assignments are kept per layout in the app's data")
{
    test::TemporaryDirectory dir;
    const std::filesystem::path file = dir.path() / "remote-inputs.json";
    {
        InputStore store(file);
        store.set("robot|controller.remote", "u1", {{"key", "Space"}, {"pad", ""}});
        store.set("robot|controller.remote", "u2", {{"key", "W"}});
        store.set("robot|controller.remote", "u2", {});
        CHECK(store.of("robot|controller.remote").size() == 1);
        CHECK(store.of("other").empty());
    }
    InputStore again(file);
    CHECK(again.of("robot|controller.remote") == Assignments{{"u1", {{"key", "Space"}}}});
    REQUIRE(base::writeFile(file, "not json"));
    CHECK(InputStore(file).of("robot|controller.remote").empty());
}
