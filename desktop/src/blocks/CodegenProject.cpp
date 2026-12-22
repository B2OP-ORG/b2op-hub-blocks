// The web app's block generators (src/blocks/generators/*.ts, src/blocks/setup.ts), in the
// order src/blocks/index.ts registers them: later ones wrap Blockly's (loops, text, variables).

#include "CodegenCore.h"

#include "blocks/JsValue.h"
#include "blocks/PyText.h"

#include <algorithm>
#include <cmath>
#include <regex>

namespace b2op::blocks::codegen
{

// ── setup.ts ─────────────────────────────────────────────────────────────────────────────────

namespace
{

const std::vector<std::pair<std::string, std::string>>& deviceKinds()
{
    // DeviceKind → (variable prefix, class in lpf2.devices), in DEVICE_VAR_PREFIX order.
    static const std::vector<std::pair<std::string, std::string>> kinds = {
        {"color_sensor", "color_sensor"},
        {"distance_sensor", "distance_sensor"},
        {"color_distance_sensor", "color_distance_sensor"},
        {"motor", "encoder_motor"},
        {"basic_motor", "basic_motor"},
    };
    return kinds;
}

std::string devVar(const std::string& port, const std::string& kind)
{
    std::string p = port;
    for (char& c : p)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return kind + "_" + p;
}

} // namespace

const std::vector<std::string>& deviceVarNames()
{
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        // DEVICE_VAR_PREFIX key order: motor, basic_motor, color_sensor, distance_sensor, color_distance_sensor.
        for (const char* port : {"A", "B", "C", "D"})
            for (const char* kind : {"motor", "basic_motor", "color_sensor", "distance_sensor", "color_distance_sensor"})
                out.push_back(devVar(port, kind));
        return out;
    }();
    return names;
}

const std::vector<std::string>& netHandlerParams()
{
    static const std::vector<std::string> params = {"msg_value", "msg_sender"};
    return params;
}

void needsLpf2(Generator& gen)
{
    gen.definitions().set("hub_lpf2_import", "import hub, lpf2");
}

namespace
{

void needsDevices(Generator& gen)
{
    needsLpf2(gen);
    gen.definitions().set("hub_devices_import", "from lpf2 import devices");
}

} // namespace

void needsLvgl(Generator& gen)
{
    needsLpf2(gen);
    gen.definitions().set("lvgl_import", "import lvgl as lv");
    gen.definitions().set("lvgl_scr", "_scr = lv.screen_active()");
}

void needsLvglImport(Generator& gen)
{
    gen.definitions().set("lvgl_import", "import lvgl as lv");
}

void needsTime(Generator& gen)
{
    gen.definitions().set("time_import", "import time");
}

bool isLvglUsed(Generator& gen)
{
    return gen.definitions().has("lvgl_import");
}

std::string registerDevice(Generator& gen, const std::string& port, const std::string& kind)
{
    needsDevices(gen);
    const std::string name = devVar(port, kind);
    std::string cls = kind;
    for (const auto& [k, c] : deviceKinds())
        if (k == kind)
            cls = c;
    gen.definitions().set("hub_setup_" + port + "_" + kind, name + " = hub.ports." + port + ".device(devices." + cls + ")");
    return name;
}

// ── loops.ts ─────────────────────────────────────────────────────────────────────────────────

namespace
{

bool isMarker(std::string_view line)
{
    return py::trim(line) == noScreenUpdate;
}

} // namespace

std::string stripNoScreenUpdate(std::string_view code)
{
    // A marker that is the only statement of its block becomes `pass`.
    const auto indentOf = [](std::string_view l) {
        std::size_t i = 0;
        while (i < l.size() && std::isspace(static_cast<unsigned char>(l[i])))
            ++i;
        return i;
    };
    const std::vector<std::string> lines = splitLines(code);
    std::vector<std::string> out;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (!isMarker(line))
        {
            out.push_back(line);
            continue;
        }
        const std::size_t indent = indentOf(line);
        const std::string* opener = nullptr;
        for (auto it = out.rbegin(); it != out.rend() && !opener; ++it)
            if (!py::trim(*it).empty() && !py::trim(*it).starts_with('#'))
                opener = &*it;
        const bool opens = opener && py::trimEnd(*opener).ends_with(':') && indentOf(*opener) < indent;
        const bool passed = opener && py::trim(*opener) == "pass" && indentOf(*opener) == indent;
        const std::string* next = nullptr;
        for (std::size_t j = i + 1; j < lines.size() && !next; ++j)
            if (!py::trim(lines[j]).empty() && !isMarker(lines[j]))
                next = &lines[j];
        if (opens && !passed && (!next || indentOf(*next) < indent))
            out.push_back(line.substr(0, indent) + "pass");
    }
    return joinLines(out);
}

std::vector<std::string> finishLoopBody(std::vector<std::string> body, const std::string& indent, Generator& gen)
{
    const auto isTopLevel = [&](const std::string& l) { return l.starts_with(indent) && !l.starts_with(indent + indent); };
    const bool suppressed = std::ranges::any_of(body, [&](const std::string& l) { return isTopLevel(l) && isMarker(l); });
    const bool hasUpdate = std::ranges::any_of(body, [&](const std::string& l) { return isTopLevel(l) && l.find("lv.timer_handler()") != std::string::npos; });
    std::erase_if(body, [&](const std::string& l) { return isTopLevel(l) && (isMarker(l) || py::trim(l) == "pass"); });
    if (!suppressed && !hasUpdate && isLvglUsed(gen))
        body.push_back(indent + "lv.timer_handler()");
    if (!std::ranges::any_of(body, [](const std::string& l) { return !py::trim(l).empty(); }))
        body.push_back(indent + "pass");
    return body;
}

// ── scene.ts ─────────────────────────────────────────────────────────────────────────────────

void needsScene(Generator& gen, const std::string& module)
{
    needsLvglImport(gen);
    gen.definitions().set("scene_import_" + module, "import " + module);
}

const SceneInfo* findScene(const CodegenContext& context, std::string_view module)
{
    for (const SceneInfo& s : context.scenes)
        if (s.module == module)
            return &s;
    return nullptr;
}

const SceneWidgetInfo* findSceneWidget(const CodegenContext& context, std::string_view module, std::string_view name)
{
    const SceneInfo* scene = findScene(context, module);
    if (!scene)
        return nullptr;
    for (const SceneWidgetInfo& w : scene->widgets)
        if (w.name == name)
            return &w;
    return nullptr;
}

std::pair<std::string, std::string> splitWidgetRef(std::string_view ref)
{
    const std::size_t dot = ref.rfind('.');
    if (dot == std::string_view::npos)
        return {std::string(), std::string(ref)};
    return {std::string(ref.substr(0, dot)), std::string(ref.substr(dot + 1))};
}

namespace
{

/// What `<module>.on(name, cb)` passes to `cb` (src/scene/model.ts eventArgs).
std::vector<std::string> eventArgs(const std::string& kind)
{
    if (kind == "list" || kind == "roller" || kind == "dropdown" || kind == "tabview")
        return {"index", "text"};
    if (kind == "slider" || kind == "checkbox" || kind == "switch")
        return {"value"};
    return {};
}

/// /\bname\b/ in JavaScript (ASCII word characters).
bool usesWord(std::string_view body, std::string_view word)
{
    for (std::size_t at = body.find(word); at != std::string_view::npos; at = body.find(word, at + 1))
    {
        const bool before = at == 0 || !py::isWord(body[at - 1]);
        const bool after = at + word.size() >= body.size() || !py::isWord(body[at + word.size()]);
        if (before && after)
            return true;
    }
    return false;
}

} // namespace

std::pair<std::string, std::string> eventParams(const std::string* kind, std::string_view body)
{
    const std::vector<std::string> args = kind ? eventArgs(*kind) : std::vector<std::string>{};
    const auto has = [&](std::string_view a) { return std::ranges::find(args, a) != args.end(); };
    std::vector<std::string> params;
    for (const std::string& a : args)
        params.push_back("ev_" + a);
    std::string prelude;
    if (!has("index") && usesWord(body, "ev_index"))
        prelude += std::string(has("value") ? "ev_index = ev_value" : "ev_index = -1") + "\n";
    if (!has("text") && usesWord(body, "ev_text"))
        prelude += std::string(has("value") ? "ev_text = str(ev_value)" : "ev_text = \"\"") + "\n";
    if (!has("value") && usesWord(body, "ev_value"))
        prelude += std::string(has("index") ? "ev_value = ev_index" : "ev_value = None") + "\n";
    return {kind ? joinLines(params, ", ") : std::string("*_args"), prelude};
}

namespace
{

using Table = std::unordered_map<std::string, BlockFunction>;

Code value(std::string text, double o)
{
    return Code::value(std::move(text), o);
}

Code statement(std::string text)
{
    return Code::statement(std::move(text));
}

std::string val(Generator& gen, const Block& b, std::string_view name, std::string_view fallback = "0")
{
    std::string code = gen.valueToCode(b, name, order::none);
    return code.empty() ? std::string(fallback) : code;
}

// ── hub.ts, advanced_hub.ts ──────────────────────────────────────────────────────────────────

void hub(Table& t)
{
    t["when_program_starts"] = [](const Block&, Generator&) { return statement(""); };
    t["program_forever"] = t["when_program_starts"];
    t["on_button_pressed"] = t["when_program_starts"];
    t["hub_wait"] = [](const Block& b, Generator& gen) {
        needsTime(gen);
        return statement("time.sleep(" + val(gen, b, "SECONDS") + ")\n");
    };
    const auto simple = [&](const char* type, const char* code) {
        t[type] = [code](const Block&, Generator& gen) {
            needsLpf2(gen);
            return statement(code);
        };
    };
    simple("hub_quit", "hub.exit()\n");
    simple("hub_imu_reset", "hub.imu.reset()\n");
    simple("hub_stop_callbacks", "hub.stop_callbacks()\n");
    simple("hub_poweroff", "hub.powerOff()\n");
    t["hub_led_color"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.led.setColorIdx(" + val(gen, b, "COLOR", "lpf2.color.BLACK") + ")\n");
    };
    t["hub_led_rgb"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        const std::string r = val(gen, b, "R");
        const std::string g = val(gen, b, "G");
        const std::string bl = val(gen, b, "B");
        return statement("hub.led.setColor(" + r + ", " + g + ", " + bl + ")\n");
    };
    t["hub_button_pressed"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return value("hub.buttons." + fieldText(b, "BTN") + "()", order::functionCall);
    };
    t["hub_imu_axis"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return value("hub.imu." + fieldText(b, "AXIS"), order::member);
    };
    t["color_literal"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return value("lpf2.color." + fieldText(b, "COLOR"), order::member);
    };

    t["hub_imu_accel"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return value("hub.imu.acceleration." + fieldText(b, "AXIS"), order::member);
    };
    t["hub_imu_gyro"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return value("hub.imu.gyro_rate." + fieldText(b, "AXIS"), order::member);
    };
    t["hub_imu_calibrated"] = [](const Block&, Generator& gen) {
        needsLpf2(gen);
        return value("hub.imu.calibrated", order::member);
    };
    t["hub_log_level"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.log.setLevel(" + fieldText(b, "LEVEL") + ")\n");
    };
    t["hub_lcd_backlight"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.lcd." + fieldText(b, "STATE") + "()\n");
    };
    t["hub_lcd_backlight_duty"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.lcd.backlight(" + val(gen, b, "DUTY", "255") + ")\n");
    };
    t["hub_lcd_fill"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.lcd.fill(" + val(gen, b, "COLOR", "0") + ")\n");
    };
    t["port_disable"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.ports." + fieldText(b, "PORT") + ".disable()\n");
    };
    t["port_enable"] = [](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.ports." + fieldText(b, "PORT") + ".disable(False)\n");
    };
}

// ── motor.ts, advanced_motor.ts, sensor.ts ───────────────────────────────────────────────────

void devices(Table& t)
{
    const auto motorStatement = [&](const char* type, std::function<std::string(const Block&, Generator&)> args, const char* kind = "motor") {
        t[type] = [args, kind](const Block& b, Generator& gen) {
            const std::string v = registerDevice(gen, fieldText(b, "PORT"), kind);
            return statement(v + args(b, gen) + "\n");
        };
    };
    motorStatement("motor_start_speed", [](const Block& b, Generator& gen) { return ".startSpeed(" + val(gen, b, "SPEED") + ")"; });
    motorStatement("motor_start_power", [](const Block& b, Generator& gen) { return ".startPower(" + val(gen, b, "POWER") + ")"; });
    motorStatement("motor_stop", [](const Block&, Generator&) { return std::string(".startPower(0)"); });
    motorStatement("motor_run_for_time", [](const Block& b, Generator& gen) {
        const std::string ms = val(gen, b, "MS");
        return ".startSpeedForTime(" + ms + ", " + val(gen, b, "SPEED") + ")";
    });
    motorStatement("motor_run_for_degrees", [](const Block& b, Generator& gen) {
        const std::string deg = val(gen, b, "DEG");
        return ".startSpeedForDegrees(" + deg + ", " + val(gen, b, "SPEED") + ")";
    });
    motorStatement("motor_goto_position", [](const Block& b, Generator& gen) {
        const std::string deg = val(gen, b, "DEG");
        return ".gotoAbsPosition(" + deg + ", " + val(gen, b, "SPEED") + ")";
    });
    motorStatement("motor_reset_encoder", [](const Block&, Generator&) { return std::string(".presetEncoder(0)"); });
    motorStatement("motor_set_acc_time", [](const Block& b, Generator& gen) { return ".setAccTime(" + val(gen, b, "MS", "500") + ", " + fieldText(b, "PROFILE") + ")"; });
    motorStatement("motor_set_dec_time", [](const Block& b, Generator& gen) { return ".setDecTime(" + val(gen, b, "MS", "500") + ", " + fieldText(b, "PROFILE") + ")"; });
    motorStatement("basic_motor_power", [](const Block& b, Generator& gen) { return ".startPower(" + val(gen, b, "POWER", "50") + ")"; }, "basic_motor");

    const auto reading = [&](const char* type, const char* kind, const char* call) {
        t[type] = [kind, call](const Block& b, Generator& gen) { return value(registerDevice(gen, fieldText(b, "PORT"), kind) + call, order::functionCall); };
    };
    reading("motor_get_position", "motor", ".getValue(2, 0)");
    reading("motor_get_speed", "motor", ".getValue(1, 0)");
    reading("color_get_color", "color_sensor", ".getColorIdx()");
    reading("color_get_reflectivity", "color_sensor", ".getReflectivity()");
    reading("color_get_rgb", "color_sensor", ".getRGB()");
    reading("distance_get", "distance_sensor", ".getDistance()");
    reading("color_distance_get_color", "color_distance_sensor", ".getColorIdx()");
    reading("color_distance_get_distance", "color_distance_sensor", ".getDistance()");
    t["color_set_light"] = [](const Block& b, Generator& gen) {
        const std::string v = registerDevice(gen, fieldText(b, "PORT"), "color_sensor");
        const std::string l1 = val(gen, b, "L1");
        const std::string l2 = val(gen, b, "L2");
        const std::string l3 = val(gen, b, "L3");
        return statement(v + ".setLight(" + l1 + ", " + l2 + ", " + l3 + ")\n");
    };
    t["distance_set_light"] = [](const Block& b, Generator& gen) {
        const std::string v = registerDevice(gen, fieldText(b, "PORT"), "distance_sensor");
        const std::string l1 = val(gen, b, "L1");
        const std::string l2 = val(gen, b, "L2");
        const std::string l3 = val(gen, b, "L3");
        const std::string l4 = val(gen, b, "L4");
        return statement(v + ".setLight(" + l1 + ", " + l2 + ", " + l3 + ", " + l4 + ")\n");
    };
}

// ── lvgl.ts ──────────────────────────────────────────────────────────────────────────────────

std::string widgetVar(Generator& gen, const std::string& prefix, const Block& block)
{
    RunState& run = gen.run();
    if (const auto it = run.widgetNames.find(block.id()); it != run.widgetNames.end())
        return it->second;
    int n = run.widgetCounters.contains(prefix) ? run.widgetCounters[prefix] : 0;
    std::string name = prefix + std::to_string(n);
    while (gen.names().getDistinctName(name, Names::Type::Variable) != name)
    {
        ++n;
        name = prefix + std::to_string(n);
    }
    run.widgetCounters[prefix] = n + 1;
    run.widgetNames[block.id()] = name;
    return name;
}

std::string coerceColor(std::string_view expr, std::string_view fallback)
{
    static const std::map<std::string, std::string, std::less<>> rgb = {
        {"BLACK", "0x000000"}, {"PINK", "0xFF69B4"},  {"PURPLE", "0x800080"}, {"BLUE", "0x0000FF"}, {"LIGHTBLUE", "0xADD8E6"}, {"CYAN", "0x00FFFF"},
        {"GREEN", "0x00FF00"}, {"YELLOW", "0xFFFF00"}, {"ORANGE", "0xFFA500"}, {"RED", "0xFF0000"},  {"WHITE", "0xFFFFFF"},     {"NONE", "0x000000"},
    };
    const std::string e(py::trim(expr.empty() ? fallback : expr));
    static constexpr std::string_view prefix = "lpf2.color.";
    if (e.starts_with(prefix) && e.size() > prefix.size() && std::ranges::all_of(e.substr(prefix.size()), [](char c) { return c >= 'A' && c <= 'Z'; }))
    {
        const auto it = rgb.find(e.substr(prefix.size()));
        return it == rgb.end() ? std::string(fallback) : it->second;
    }
    return e;
}

void lvgl(Table& t)
{
    const auto color = [](Generator& gen, const Block& b, const char* fallback) { return coerceColor(val(gen, b, "COLOR"), fallback); };
    t["lvgl_screen_bg"] = [color](const Block& b, Generator& gen) {
        needsLvgl(gen);
        return statement("_scr.set_style_bg_color(lv.color_hex(" + color(gen, b, "0x000000") + "), 0)\n");
    };
    t["lvgl_clear_screen"] = [](const Block&, Generator& gen) {
        needsLvgl(gen);
        return statement("_scr.clean()\n");
    };
    t["lvgl_label"] = [](const Block& b, Generator& gen) {
        needsLvgl(gen);
        const std::string v = widgetVar(gen, "label", b);
        const std::string text = val(gen, b, "TEXT", "\"\"");
        const std::string x = val(gen, b, "X", "0");
        const std::string y = val(gen, b, "Y", "0");
        return statement(v + " = lv.label(_scr)\n" + v + ".set_text(" + text + ")\n" + v + ".set_pos(" + x + ", " + y + ")\n");
    };
    t["lvgl_rect"] = [color](const Block& b, Generator& gen) {
        needsLvgl(gen);
        const std::string v = widgetVar(gen, "rect", b);
        const std::string x = val(gen, b, "X", "0");
        const std::string y = val(gen, b, "Y", "0");
        const std::string w = val(gen, b, "W", "20");
        const std::string h = val(gen, b, "H", "20");
        const std::string c = color(gen, b, "0xFFFFFF");
        return statement(v + " = lv.obj(_scr)\n" + v + ".set_pos(" + x + ", " + y + ")\n" + v + ".set_size(" + w + ", " + h + ")\n" + v +
                         ".set_style_bg_color(lv.color_hex(" + c + "), 0)\n" + v + ".set_style_border_width(0, 0)\n" + v + ".set_style_radius(0, 0)\n" + v +
                         ".set_style_pad_all(0, 0)\n");
    };
    t["lvgl_circle"] = [color](const Block& b, Generator& gen) {
        needsLvgl(gen);
        const std::string v = widgetVar(gen, "circle", b);
        const std::string d = val(gen, b, "D", "20");
        const std::string x = val(gen, b, "X", "0");
        const std::string y = val(gen, b, "Y", "0");
        const std::string c = color(gen, b, "0xFFFFFF");
        return statement(v + " = lv.obj(_scr)\n" + v + ".set_pos(" + x + ", " + y + ")\n" + v + ".set_size(" + d + ", " + d + ")\n" + v +
                         ".set_style_bg_color(lv.color_hex(" + c + "), 0)\n" + v + ".set_style_border_width(0, 0)\n" + v +
                         ".set_style_radius(lv.RADIUS_CIRCLE, 0)\n" + v + ".set_style_pad_all(0, 0)\n");
    };
    t["lvgl_line"] = [color](const Block& b, Generator& gen) {
        needsLvgl(gen);
        const std::string v = widgetVar(gen, "line", b);
        const std::string pts = v + "_pts";
        const std::string x1 = val(gen, b, "X1", "0");
        const std::string y1 = val(gen, b, "Y1", "0");
        const std::string x2 = val(gen, b, "X2", "10");
        const std::string y2 = val(gen, b, "Y2", "10");
        const std::string c = color(gen, b, "0xFFFFFF");
        const std::string width = val(gen, b, "WIDTH", "1");
        return statement(v + " = lv.line(_scr)\n" + pts + " = [{\"x\": " + x1 + ", \"y\": " + y1 + "}, {\"x\": " + x2 + ", \"y\": " + y2 + "}]\n" + v +
                         ".set_points(" + pts + ", 2)\n" + v + ".set_style_line_color(lv.color_hex(" + c + "), 0)\n" + v + ".set_style_line_width(" + width +
                         ", 0)\n");
    };
    t["lvgl_update_screen"] = [](const Block&, Generator& gen) {
        needsLvgl(gen);
        return statement("lv.timer_handler()\n");
    };
    t["lvgl_no_screen_update"] = [](const Block&, Generator&) { return statement(std::string(noScreenUpdate) + "\n"); };
    t["lvgl_hex_color"] = [](const Block& b, Generator&) {
        std::string hex = fieldText(b, "HEX");
        if (hex.starts_with('#'))
            hex.erase(0, 1);
        if (hex.size() >= 2 && hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X'))
            hex.erase(0, 2);
        // parseInt(hex, 16): the hex digits at the start; NaN gives 0.
        double n = 0;
        bool any = false;
        std::size_t i = 0;
        while (i < hex.size() && std::isspace(static_cast<unsigned char>(hex[i])))
            ++i;
        bool negative = false;
        if (i < hex.size() && (hex[i] == '-' || hex[i] == '+'))
            negative = hex[i++] == '-';
        if (i + 1 < hex.size() && hex[i] == '0' && (hex[i + 1] == 'x' || hex[i + 1] == 'X'))
            i += 2;
        for (; i < hex.size() && std::isxdigit(static_cast<unsigned char>(hex[i])); ++i)
        {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(hex[i])));
            n = n * 16 + (c <= '9' ? c - '0' : c - 'a' + 10);
            any = true;
        }
        if (!any)
            n = 0;
        if (negative)
            n = -n;
        // (n).toString(16).padStart(6, "0").toUpperCase()
        std::string digits;
        const bool minus = n < 0;
        double m = std::abs(n);
        if (m == 0)
            digits = "0";
        while (m >= 1)
        {
            const int d = static_cast<int>(std::fmod(m, 16));
            digits.insert(digits.begin(), "0123456789ABCDEF"[d]);
            m = std::floor(m / 16);
        }
        if (minus)
            digits.insert(digits.begin(), '-');
        while (digits.size() < 6)
            digits.insert(digits.begin(), '0');
        return value("0x" + digits, order::atomic);
    };
}

// ── neopixel.ts ──────────────────────────────────────────────────────────────────────────────

void neopixel(Table& t)
{
    const auto needs = [](Generator& gen) {
        gen.definitions().set("machine_import", "import machine");
        gen.definitions().set("neopixel_import", "from neopixel import NeoPixel");
    };
    static const std::string hsv = "def _neopixel_hsv_to_rgb(h, s, v):\n"
                                   "    h = h % 1.0\n"
                                   "    i = int(h * 6.0)\n"
                                   "    f = (h * 6.0) - i\n"
                                   "    p = v * (1.0 - s)\n"
                                   "    q = v * (1.0 - s * f)\n"
                                   "    t = v * (1.0 - s * (1.0 - f))\n"
                                   "    if i == 0: r, g, b = v, t, p\n"
                                   "    elif i == 1: r, g, b = q, v, p\n"
                                   "    elif i == 2: r, g, b = p, v, t\n"
                                   "    elif i == 3: r, g, b = p, q, v\n"
                                   "    elif i == 4: r, g, b = t, p, v\n"
                                   "    else: r, g, b = v, p, q\n"
                                   "    return (int(r * 255), int(g * 255), int(b * 255))";
    static const std::string rainbow = "def _neopixel_draw_rainbow(strip, start_hue, hue_increment, saturation, value):\n"
                                       "    n = strip.n if hasattr(strip, 'n') else len(strip)\n"
                                       "    for i in range(n):\n"
                                       "        r, g, b = _neopixel_hsv_to_rgb(start_hue + i * hue_increment, saturation, value)\n"
                                       "        strip[i] = (r, g, b)\n"
                                       "    strip.write()";
    const auto strip = [](Generator& gen, const Block& b) { return gen.getVariableName(fieldText(b, "STRIP")); };

    t["neopixel_init"] = [needs, strip](const Block& b, Generator& gen) {
        needsLpf2(gen);
        needs(gen);
        const std::string port = fieldText(b, "PORT");
        const std::string pin = fieldText(b, "PIN");
        const std::string num = val(gen, b, "NUM", "8");
        return statement("hub.ports." + port + ".disable()\n" + strip(gen, b) + " = NeoPixel(machine.Pin(hub.board.PORT_" + port + "_ID_" + pin + "), " + num + ")\n");
    };
    t["neopixel_init_pin"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        const std::string pin = val(gen, b, "PIN", "0");
        const std::string num = val(gen, b, "NUM", "8");
        return statement(strip(gen, b) + " = NeoPixel(machine.Pin(" + pin + "), " + num + ")\n");
    };
    t["neopixel_set_rgb"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        const std::string i = val(gen, b, "INDEX", "0");
        const std::string r = val(gen, b, "R", "0");
        const std::string g = val(gen, b, "G", "0");
        const std::string bl = val(gen, b, "B", "0");
        return statement(strip(gen, b) + "[" + i + "] = (" + r + ", " + g + ", " + bl + ")\n");
    };
    t["neopixel_set_hsv"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        gen.definitions().set("neopixel_hsv_to_rgb", hsv);
        const std::string i = val(gen, b, "INDEX", "0");
        const std::string h = val(gen, b, "H", "0");
        const std::string s = val(gen, b, "S", "1");
        const std::string v = val(gen, b, "V", "1");
        return statement(strip(gen, b) + "[" + i + "] = _neopixel_hsv_to_rgb(" + h + ", " + s + ", " + v + ")\n");
    };
    t["neopixel_fill"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        const std::string r = val(gen, b, "R", "0");
        const std::string g = val(gen, b, "G", "0");
        const std::string bl = val(gen, b, "B", "0");
        return statement(strip(gen, b) + ".fill((" + r + ", " + g + ", " + bl + "))\n");
    };
    t["neopixel_clear"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        const std::string s = strip(gen, b);
        return statement(s + ".fill((0, 0, 0))\n" + s + ".write()\n");
    };
    t["neopixel_rainbow"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        gen.definitions().set("neopixel_hsv_to_rgb", hsv);
        gen.definitions().set("neopixel_draw_rainbow", rainbow);
        const std::string start = val(gen, b, "START", "0");
        const std::string step = val(gen, b, "STEP", "0.125");
        const std::string sat = val(gen, b, "SAT", "1");
        const std::string value = val(gen, b, "VAL", "1");
        return statement("_neopixel_draw_rainbow(" + strip(gen, b) + ", " + start + ", " + step + ", " + sat + ", " + value + ")\n");
    };
    t["neopixel_write"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        return statement(strip(gen, b) + ".write()\n");
    };
    t["neopixel_length"] = [needs, strip](const Block& b, Generator& gen) {
        needs(gen);
        return value(strip(gen, b) + ".n", order::member);
    };
}

// ── raw.ts ───────────────────────────────────────────────────────────────────────────────────

/// rawExprOrder(): atoms bind tightest, anything with an operator gets NONE.
double rawExprOrder(std::string_view code)
{
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i < code.size(); ++i)
    {
        const char c = code[i];
        if (quote)
        {
            if (c == '\\')
                ++i;
            else if (c == quote)
                quote = 0;
            continue;
        }
        if (c == '\'' || c == '"')
            quote = c;
        else if (c == '(' || c == '[' || c == '{')
            ++depth;
        else if (c == ')' || c == ']' || c == '}')
            --depth;
        else if (depth == 0)
        {
            const bool space = std::isspace(static_cast<unsigned char>(c)) != 0;
            if (space || std::string_view("+-*/%<>=!&|^~@:,").find(c) != std::string_view::npos)
            {
                // A leading minus on a number literal is still one atom: /^-\d[\d.]*$/
                if (c == '-' && i == 0 && code.size() >= 2 && std::isdigit(static_cast<unsigned char>(code[1])) &&
                    std::ranges::all_of(code.substr(2), [](char d) { return std::isdigit(static_cast<unsigned char>(d)) || d == '.'; }))
                    return order::unarySign;
                return order::none;
            }
        }
    }
    return order::atomic;
}

/// IMPORT_RE in raw.ts.
bool isImportLine(const std::string& line)
{
    static const std::regex re(R"(^(?:import\s+[\w.]+(?:\s+as\s+\w+)?(?:\s*,\s*[\w.]+(?:\s+as\s+\w+)?)*|from\s+\.*[\w.]*\s+import\s+.+)$)");
    return std::regex_match(line, re);
}

void raw(Table& t)
{
    t["raw_python"] = [](const Block& b, Generator&) {
        const std::string code = b.data().value_or("");
        if (code.empty())
            return statement("");
        return statement(code.ends_with('\n') ? code : code + "\n");
    };
    t["raw_python_expr"] = [](const Block& b, Generator&) {
        std::string code(py::trim(fieldText(b, "CODE")));
        if (code.empty())
            code = "None";
        return value(code, rawExprOrder(code));
    };
    t["python_import"] = [](const Block& b, Generator& gen) {
        // .trim().replace(/\s+/g, " ")
        std::string line;
        bool space = false;
        for (char c : py::trim(fieldText(b, "CODE")))
        {
            if (std::isspace(static_cast<unsigned char>(c)))
                space = true;
            else
            {
                if (space)
                    line += ' ';
                space = false;
                line += c;
            }
        }
        if (isImportLine(line))
            gen.definitions().set("import_block:" + line, line);
        return statement("");
    };
}

// ── remote.ts ────────────────────────────────────────────────────────────────────────────────

const RemoteSymbol* findSymbol(const CodegenContext& context, std::string_view role, std::string_view name)
{
    for (const RemoteSymbol& s : context.remotes)
        if ((role == "any" || s.role == role) && s.name == name)
            return &s;
    return nullptr;
}

/// isAttrName() in src/remote/layout.ts.
bool isAttrName(std::string_view name)
{
    static const std::set<std::string, std::less<>> keywords = {
        "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del", "elif",
        "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or",
        "pass", "raise", "return", "try", "while", "with", "yield",
    };
    static const std::set<std::string, std::less<>> moduleNames = {"get", "items", "age_ms", "send", "create_message", "INT", "FLOAT", "BOOL", "STR"};
    if (name.empty() || (name[0] >= '0' && name[0] <= '9') || !py::isWordText(name) || name[0] == '_')
        return false;
    return !keywords.contains(name) && !moduleNames.contains(name);
}

void remote(Table& t)
{
    for (const auto& [type, empty] : std::vector<std::pair<std::string, std::string>>{{"remote_get_number", "0"}, {"remote_get_bool", "False"}, {"remote_get_text", "''"}})
    {
        t[type] = [empty](const Block& b, Generator& gen) {
            const std::string name = fieldText(b, "NAME");
            if (name.empty() || !findSymbol(gen.context(), "control", name))
                return value(empty, order::atomic);
            gen.definitions().set("remote_import", "import remote");
            if (isAttrName(name))
                return value("remote." + name, order::member);
            return value("remote.get(" + pyString(name) + ")", order::functionCall);
        };
    }
    t["remote_set_indicator"] = [](const Block& b, Generator& gen) {
        const std::string name = fieldText(b, "NAME");
        if (name.empty())
            return statement("");
        const RemoteSymbol* sym = findSymbol(gen.context(), "any", name);
        if (!sym)
            return statement("pass  # remote name " + pyString(name) + " not defined\n");
        gen.definitions().set("remote_import", "import remote");
        auto& declared = gen.run().declared;
        auto entry = std::ranges::find_if(declared, [&](const auto& d) { return d.first == name; });
        if (entry == declared.end())
        {
            declared.emplace_back(name, std::make_pair(sym->id, sym->type));
            entry = declared.end() - 1;
        }
        const auto [id, type] = entry->second;
        // writeDeclarations(): by id, then name.
        auto sorted = declared;
        std::ranges::stable_sort(sorted, [](const auto& a, const auto& c) { return a.second.first != c.second.first ? a.second.first < c.second.first : a.first < c.first; });
        std::vector<std::string> lines;
        static const char* consts[] = {"remote.INT", "remote.FLOAT", "remote.BOOL", "remote.STR"};
        for (const auto& [n, d] : sorted)
            lines.push_back("remote.create_message(" + std::to_string(d.first) + ", " + pyString(n) + ", " + consts[static_cast<int>(d.second)] + ")");
        gen.definitions().set("remote_messages", joinLines(lines));
        const Block* target = inputTarget(b, "VALUE");
        std::string v = gen.valueToCode(b, "VALUE", order::none);
        const auto isInteger = [](const std::string& s) {
            // /^-?\d+$/
            std::size_t i = s.starts_with('-') ? 1 : 0;
            return i < s.size() && std::ranges::all_of(s.substr(i), [](char c) { return c >= '0' && c <= '9'; });
        };
        if (v.empty())
            v = type == RemoteType::Str ? "\"\"" : type == RemoteType::Bool ? "False" : "0";
        else if (type == RemoteType::Int && !(target && target->type() == "math_number" && isInteger(v)))
            v = "int(" + v + ")";
        else if (type == RemoteType::Str && !outputsString(target))
            v = "str(" + v + ")";
        return statement("remote.send(" + std::to_string(id) + ", " + v + ")\n");
    };
}

// ── scene.ts ─────────────────────────────────────────────────────────────────────────────────

struct WidgetRef
{
    std::string module;
    std::string name;
    std::string w;
    std::string kind;
};

WidgetRef widgetRef(Generator& gen, const Block& b)
{
    const auto [module, name] = splitWidgetRef(fieldText(b, "WIDGET"));
    const SceneWidgetInfo* info = !module.empty() && !name.empty() ? findSceneWidget(gen.context(), module, name) : nullptr;
    if (!info)
        return {module, "", "", ""};
    needsScene(gen, module);
    return {module, name, module + "." + name, info->kind};
}

std::string missing(const Block& b)
{
    return "pass  # scene widget \"" + fieldText(b, "WIDGET") + "\" not found\n";
}

std::string sceneOf(Generator& gen, const Block& b)
{
    const std::string m = fieldText(b, "SCENE");
    if (m.empty() || !findScene(gen.context(), m))
        return {};
    needsScene(gen, m);
    return m;
}

void scene(Table& t)
{
    t["scene_show"] = [](const Block& b, Generator& gen) {
        const std::string m = sceneOf(gen, b);
        return statement(!m.empty() ? m + ".show()\n" : "pass  # scene \"" + fieldText(b, "SCENE") + "\" not found\n");
    };
    t["scene_hide"] = [](const Block& b, Generator& gen) {
        const std::string m = sceneOf(gen, b);
        return statement(!m.empty() ? m + ".hide()\n" : "pass  # scene \"" + fieldText(b, "SCENE") + "\" not found\n");
    };
    t["scene_is_shown"] = [](const Block& b, Generator& gen) {
        const std::string m = sceneOf(gen, b);
        return !m.empty() ? value(m + ".is_shown()", order::functionCall) : value("False", order::atomic);
    };
    t["scene_set_text"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        const std::string text = val(gen, b, "TEXT", "\"\"");
        if (r.kind == "button")
            return statement(r.w + "_label.set_text(" + text + ")\n");
        if (r.kind == "qrcode")
            return statement(r.module + ".set_qr(\"" + r.name + "\", " + text + ")\n");
        return statement(r.w + ".set_text(" + text + ")\n");
    };
    t["scene_set_value"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        const std::string v = "int(" + val(gen, b, "VALUE") + ")";
        if (r.kind == "arc")
            return statement(r.w + ".set_value(" + v + ")\n");
        if (r.kind == "roller")
            return statement(r.w + ".set_selected(" + v + ", False)\n");
        if (r.kind == "dropdown")
            return statement(r.w + ".set_selected(" + v + ")\n");
        if (r.kind == "tabview")
            return statement(r.w + ".set_active(" + v + ", False)\n");
        return statement(r.w + ".set_value(" + v + ", False)\n");
    };
    t["scene_get_value"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return value("0", order::atomic);
        if (r.kind == "list")
            return value(r.module + ".selected_index(\"" + r.name + "\")", order::functionCall);
        if (r.kind == "roller" || r.kind == "dropdown")
            return value(r.w + ".get_selected()", order::functionCall);
        if (r.kind == "tabview")
            return value(r.w + ".get_tab_active()", order::functionCall);
        return value(r.w + ".get_value()", order::functionCall);
    };
    t["scene_selected_text"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        return !r.name.empty() ? value(r.module + ".selected_text(\"" + r.name + "\")", order::functionCall) : value("\"\"", order::atomic);
    };
    t["scene_set_items"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        return statement(r.module + ".set_items(\"" + r.name + "\", [str(_i) for _i in " + val(gen, b, "ITEMS", "[]") + "])\n");
    };
    t["scene_set_checked"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        const std::string on = val(gen, b, "STATE", "True");
        if (r.kind == "led")
            return statement("if " + on + ":\n" + gen.indent + r.w + ".on()\nelse:\n" + gen.indent + r.w + ".off()\n");
        return statement("if " + on + ":\n" + gen.indent + r.w + ".add_state(lv.STATE.CHECKED)\nelse:\n" + gen.indent + r.w + ".remove_state(lv.STATE.CHECKED)\n");
    };
    t["scene_is_checked"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        return !r.name.empty() ? value(r.w + ".has_state(lv.STATE.CHECKED)", order::functionCall) : value("False", order::atomic);
    };
    t["scene_set_color"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        const std::string c = "lv.color_hex(" + coerceColor(val(gen, b, "COLOR"), "0xFFFFFF") + ")";
        if (fieldText(b, "PART") == "BG")
            return statement(r.w + ".set_style_bg_color(" + c + ", 0)\n" + r.w + ".set_style_bg_opa(lv.OPA.COVER, 0)\n");
        const std::string& k = r.kind;
        if (k == "button")
            return statement(r.w + "_label.set_style_text_color(" + c + ", 0)\n");
        if (k == "bar" || k == "slider")
            return statement(r.w + ".set_style_bg_color(" + c + ", lv.PART.INDICATOR)\n");
        if (k == "arc" || k == "spinner")
            return statement(r.w + ".set_style_arc_color(" + c + ", lv.PART.INDICATOR)\n");
        if (k == "line")
            return statement(r.w + ".set_style_line_color(" + c + ", 0)\n");
        if (k == "led")
            return statement(r.w + ".set_color(" + c + ")\n");
        if (k == "chart")
            return statement(r.w + ".set_series_color(" + r.w + "_series, " + c + ")\n");
        if (k == "roller")
            return statement(r.w + ".set_style_bg_color(" + c + ", lv.PART.SELECTED)\n");
        if (k == "switch")
            return statement(r.w + ".set_style_bg_color(" + c + ", lv.PART.INDICATOR | lv.STATE.CHECKED)\n");
        if (k == "qrcode")
            return statement(r.w + ".set_dark_color(" + c + ")\n");
        return statement(r.w + ".set_style_text_color(" + c + ", 0)\n");
    };
    t["scene_set_visible"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        return statement(fieldText(b, "SHOW") == "HIDE" ? r.w + ".add_flag(lv.obj.FLAG.HIDDEN)\n" : r.w + ".remove_flag(lv.obj.FLAG.HIDDEN)\n");
    };
    t["scene_move"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        const std::string x = val(gen, b, "X");
        return statement(r.w + ".set_pos(int(" + x + "), int(" + val(gen, b, "Y") + "))\n");
    };
    t["scene_focus"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        return statement(r.kind == "list" ? "lv.group_focus_obj(" + r.w + "_buttons[0])\n" : "lv.group_focus_obj(" + r.w + ")\n");
    };
    t["scene_chart_add"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        return statement(r.w + ".set_next_value(" + r.w + "_series, int(" + val(gen, b, "VALUE") + "))\n");
    };
    t["scene_chart_points"] = [](const Block& b, Generator& gen) {
        const WidgetRef r = widgetRef(gen, b);
        if (r.name.empty())
            return statement(missing(b));
        return statement(r.w + ".set_point_count(max(2, int(" + val(gen, b, "COUNT") + ")))\n");
    };
    t["scene_on_event"] = [](const Block&, Generator&) { return statement(""); };
    t["scene_event_index"] = [](const Block&, Generator&) { return value("ev_index", order::atomic); };
    t["scene_event_text"] = [](const Block&, Generator&) { return value("ev_text", order::atomic); };
    t["scene_event_value"] = [](const Block&, Generator&) { return value("ev_value", order::atomic); };
}

// ── pins.ts ──────────────────────────────────────────────────────────────────────────────────

void pins(Table& t)
{
    static const std::string gpio = "_gpio = {}\n_pwm = {}\n\n\n"
                                    "def _pin(n, mode, pull=-1):\n"
                                    "    # GPIO n as an input / output; pull -1 keeps the pull set before.\n"
                                    "    if n in _pwm:\n"
                                    "        _pwm.pop(n).deinit()\n"
                                    "    cur = _gpio.get(n)\n"
                                    "    if cur and cur[1] == mode and (pull == -1 or cur[2] == pull):\n"
                                    "        return cur[0]\n"
                                    "    if pull == -1:\n"
                                    "        pull = cur[2] if cur and cur[1] == mode else None\n"
                                    "    p = Pin(n, mode, pull)\n"
                                    "    _gpio[n] = (p, mode, pull)\n"
                                    "    return p";
    static const std::string toggle = "def _pin_toggle(n):\n    p = _pin(n, Pin.OUT)\n    p.value(not p.value())";
    static const std::string adc = "_adc = {}\n\n\n"
                                   "def _analog(n, mv=False):\n"
                                   "    a = _adc.get(n)\n"
                                   "    if a is None:\n"
                                   "        a = _adc[n] = ADC(n)\n"
                                   "    return a.read_uv() // 1000 if mv else a.read()";
    static const std::string pwm = "def _pwm_set(n, freq, duty):\n"
                                   "    _gpio.pop(n, None)\n"
                                   "    p = _pwm.get(n)\n"
                                   "    if p is None:\n"
                                   "        p = _pwm[n] = PWM(n, freq=int(freq))\n"
                                   "    else:\n"
                                   "        p.freq(int(freq))\n"
                                   "    p.duty_u16(int(max(0, min(100, duty)) * 65535 / 100))\n"
                                   "\n"
                                   "\n"
                                   "def _pwm_off(n):\n"
                                   "    if n in _pwm:\n"
                                   "        _pwm.pop(n).deinit()";
    // `from machine import …` with every name any pin block so far needed, sorted.
    const auto needs = [](Generator& gen, std::initializer_list<const char*> names) {
        std::string have = gen.definitions().get("pins_import");
        static constexpr std::string_view prefix = "from machine import ";
        if (have.starts_with(prefix))
            have.erase(0, prefix.size());
        std::vector<std::string> list;
        std::size_t start = 0;
        while (start <= have.size())
        {
            const std::size_t sep = have.find(", ", start);
            std::string item = have.substr(start, sep == std::string::npos ? std::string::npos : sep - start);
            if (!item.empty() && std::ranges::find(list, item) == list.end())
                list.push_back(item);
            if (sep == std::string::npos)
                break;
            start = sep + 2;
        }
        for (const char* n : names)
            if (std::ranges::find(list, n) == list.end())
                list.emplace_back(n);
        std::ranges::sort(list);
        gen.definitions().set("pins_import", "from machine import " + joinLines(list, ", "));
    };
    const auto needsGpio = [needs](Generator& gen) {
        needs(gen, {"Pin"});
        gen.definitions().set("pins_gpio_helper", gpio);
    };
    const auto pin = [](Generator& gen, const Block& b) { return val(gen, b, "PIN", "0"); };

    t["pin_number"] = [](const Block& b, Generator&) {
        // String(Number(value) || 0)
        const double n = jsStringToNumber(py::trim(fieldText(b, "PIN"))).value_or(0);
        return value(jsNum(std::isnan(n) || n == 0 ? 0 : n), order::atomic);
    };
    t["pin_number_adc"] = t["pin_number"];
    t["pin_write"] = [needsGpio, pin](const Block& b, Generator& gen) {
        needsGpio(gen);
        return statement("_pin(" + pin(gen, b) + ", Pin.OUT).value(" + (fieldText(b, "LEVEL") == "0" ? "0" : "1") + ")\n");
    };
    t["pin_write_value"] = [needsGpio, pin](const Block& b, Generator& gen) {
        needsGpio(gen);
        const std::string v = val(gen, b, "VALUE", "False");
        return statement("_pin(" + pin(gen, b) + ", Pin.OUT).value(1 if " + v + " else 0)\n");
    };
    t["pin_toggle"] = [needsGpio, pin](const Block& b, Generator& gen) {
        needsGpio(gen);
        gen.definitions().set("pins_toggle_helper", toggle);
        return statement("_pin_toggle(" + pin(gen, b) + ")\n");
    };
    t["pin_input_mode"] = [needsGpio, pin](const Block& b, Generator& gen) {
        needsGpio(gen);
        const std::string pull = fieldText(b, "PULL");
        return statement("_pin(" + pin(gen, b) + ", Pin.IN, " + (pull == "PULL_UP" || pull == "PULL_DOWN" ? "Pin." + pull : std::string("None")) + ")\n");
    };
    t["pin_read"] = [needsGpio, pin](const Block& b, Generator& gen) {
        needsGpio(gen);
        return value("_pin(" + pin(gen, b) + ", Pin.IN).value() == 1", order::relational);
    };
    t["pin_analog_read"] = [needs, pin](const Block& b, Generator& gen) {
        needs(gen, {"ADC"});
        gen.definitions().set("pins_adc_helper", adc);
        return value("_analog(" + pin(gen, b) + (fieldText(b, "UNIT") == "mv" ? ", True" : "") + ")", order::functionCall);
    };
    t["pin_pwm"] = [needs, needsGpio, pin](const Block& b, Generator& gen) {
        needsGpio(gen);
        needs(gen, {"PWM"});
        gen.definitions().set("pins_pwm_helper", pwm);
        const std::string freq = val(gen, b, "FREQ", "1000");
        const std::string duty = val(gen, b, "DUTY", "50");
        return statement("_pwm_set(" + pin(gen, b) + ", " + freq + ", " + duty + ")\n");
    };
    t["pin_pwm_off"] = [needs, needsGpio, pin](const Block& b, Generator& gen) {
        needsGpio(gen);
        needs(gen, {"PWM"});
        gen.definitions().set("pins_pwm_helper", pwm);
        return statement("_pwm_off(" + pin(gen, b) + ")\n");
    };
}

// ── net.ts ───────────────────────────────────────────────────────────────────────────────────

void net(Table& t)
{
    const auto name = [](const Block& b) { return pyString(fieldText(b, "NAME")); };
    const auto to = [](const Block& b) {
        const std::string hub = fieldText(b, "TO");
        return hub.empty() ? std::string() : ", to=" + pyString(hub);
    };
    t["net_send"] = [name, to](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.net.send(" + name(b) + to(b) + ")\n");
    };
    t["net_send_value"] = [name, to](const Block& b, Generator& gen) {
        needsLpf2(gen);
        const std::string v = val(gen, b, "VALUE", "None");
        return statement("hub.net.send(" + name(b) + ", " + v + to(b) + ")\n");
    };
    t["net_on_message"] = [](const Block&, Generator&) { return statement(""); };
    t["net_message_value"] = [](const Block&, Generator&) { return value("msg_value", order::atomic); };
    t["net_message_sender"] = [](const Block&, Generator&) { return value("msg_sender", order::atomic); };
    t["net_received"] = [name](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return value("hub.net.received(" + name(b) + ")", order::functionCall);
    };
    t["net_last_value"] = [name](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return value("hub.net.last(" + name(b) + ")", order::functionCall);
    };
    t["net_wait"] = [name](const Block& b, Generator& gen) {
        needsLpf2(gen);
        return statement("hub.net.wait(" + name(b) + ")\n");
    };
    t["net_wait_timeout"] = [name](const Block& b, Generator& gen) {
        needsLpf2(gen);
        const std::string ms = val(gen, b, "MS", "0");
        return value("hub.net.wait(" + name(b) + ", " + ms + ")", order::functionCall);
    };
    t["net_hub_name"] = [](const Block&, Generator& gen) {
        needsLpf2(gen);
        return value("hub.net.name()", order::functionCall);
    };
}

// ── Wrappers of Blockly's generators ─────────────────────────────────────────────────────────

/// registerLoopSleepOverrides(): loop bodies get `lv.timer_handler()` when LVGL is used.
void loopOverrides(Table& t)
{
    for (const char* type : {"controls_whileUntil", "controls_repeat", "controls_repeat_ext", "controls_for", "controls_forEach"})
    {
        const auto it = t.find(type);
        if (it == t.end())
            continue;
        BlockFunction original = it->second;
        it->second = [original](const Block& b, Generator& gen) {
            Code result = original(b, gen);
            if (result.kind != Code::Kind::Statement || result.text.empty())
                return result;
            std::string code = result.text;
            while (!code.empty() && code.back() == '\n')
                code.pop_back();
            std::vector<std::string> lines = splitLines(code);
            const auto bodyStart = std::ranges::find_if(lines, [&](const std::string& l) { return l.starts_with(gen.indent); });
            if (bodyStart == lines.end())
                return result;
            std::vector<std::string> header(lines.begin(), bodyStart);
            std::vector<std::string> body = finishLoopBody(std::vector<std::string>(bodyStart, lines.end()), gen.indent, gen);
            header.insert(header.end(), body.begin(), body.end());
            return Code::statement(joinLines(header) + "\n");
        };
    }
}

/// registerTextGenerators(): title case and reverse without what MicroPython lacks.
void textOverrides(Table& t)
{
    BlockFunction changeCase = t.at("text_changeCase");
    t["text_changeCase"] = [changeCase](const Block& b, Generator& gen) {
        if (fieldText(b, "CASE") != "TITLECASE")
            return changeCase(b, gen);
        const std::string fn = gen.provideFunction("text_to_title_case", "def " + std::string(Generator::functionNamePlaceholder) +
                                                                             "(s):\n    return \" \".join([w[:1].upper() + w[1:].lower() for w in s.split(\" \")])");
        return value(fn + "(" + val(gen, b, "TEXT", "''") + ")", order::functionCall);
    };
    t["text_reverse"] = [](const Block& b, Generator& gen) {
        const std::string fn = gen.provideFunction("text_reverse", "def " + std::string(Generator::functionNamePlaceholder) +
                                                                       "(s):\n    return \"\".join([s[i] for i in range(len(s) - 1, -1, -1)])");
        return value(fn + "(" + val(gen, b, "TEXT", "''") + ")", order::functionCall);
    };
}

/// registerVariableGenerators(): `x += v` written back as such.
void variableOverrides(Table& t)
{
    BlockFunction original = t.at("variables_set");
    t["variables_set"] = [original](const Block& b, Generator& gen) {
        if (b.data() && *b.data() == "aug")
        {
            const std::string id = fieldText(b, "VAR");
            const Block* v = inputTarget(b, "VALUE");
            const auto self = [&](const Block* x) { return x && x->type() == "variables_get" && fieldText(*x, "VAR") == id; };
            static const std::map<std::string, std::string, std::less<>> ops = {{"ADD", "+"}, {"MINUS", "-"}, {"MULTIPLY", "*"}, {"DIVIDE", "/"}, {"POWER", "**"}};
            std::string op;
            std::string rhs;
            if (v && v->type() == "math_arithmetic" && self(inputTarget(*v, "A")))
            {
                const auto it = ops.find(fieldText(*v, "OP"));
                op = it == ops.end() ? std::string() : it->second;
                rhs = gen.valueToCode(*v, "B", order::none);
            }
            else if (v && v->type() == "math_modulo" && self(inputTarget(*v, "DIVIDEND")))
            {
                op = "%";
                rhs = gen.valueToCode(*v, "DIVISOR", order::none);
            }
            if (!op.empty() && !rhs.empty())
                return Code::statement(gen.getVariableName(id) + " " + op + "= " + rhs + "\n");
        }
        return original(b, gen);
    };
}

} // namespace

void registerProject(std::unordered_map<std::string, BlockFunction>& table)
{
    hub(table);
    devices(table);
    lvgl(table);
    neopixel(table);
    raw(table);
    remote(table);
    scene(table);
    pins(table);
    net(table);
    // Placeholders of Python → blocks' templates (src/codegen/pythonToBlocks/templates.ts).
    table["tpl_value"] = [](const Block& b, Generator&) { return value("__tplv_" + b.data().value_or("") + "__", order::atomic); };
    table["tpl_stmt"] = [](const Block& b, Generator&) { return statement("__tpls_" + b.data().value_or("") + "__\n"); };
    loopOverrides(table);
    textOverrides(table);
    variableOverrides(table);
}

} // namespace b2op::blocks::codegen
