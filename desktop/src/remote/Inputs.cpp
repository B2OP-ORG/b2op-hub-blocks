#include "remote/Inputs.h"

#include "base/JsValue.h"
#include "base/Log.h"
#include "remote/Edit.h"

#include <algorithm>
#include <cmath>

namespace b2op::remote
{

namespace
{

/// A key or button counts as down from half way.
bool isDown(const InputLevel& level, const Assignment& a, std::string_view slot)
{
    const auto it = a.find(std::string(slot));
    return it != a.end() && !it->second.empty() && level(it->second) >= 0.5f;
}

/// -1..1 of an axis: a stick direction pair, or 0..1 of a trigger.
double axisLevel(const InputLevel& level, std::string_view axis)
{
    const auto stick = [&](std::string_view side, std::string_view minus, std::string_view plus) {
        const std::string base = "Gamepad" + std::string(side) + "Stick";
        return static_cast<double>(level(base + std::string(plus))) - static_cast<double>(level(base + std::string(minus)));
    };
    if (axis == "GamepadLStickX")
        return stick("L", "Left", "Right");
    if (axis == "GamepadLStickY")
        return stick("L", "Down", "Up");
    if (axis == "GamepadRStickX")
        return stick("R", "Left", "Right");
    if (axis == "GamepadRStickY")
        return stick("R", "Down", "Up");
    if (axis == "GamepadL2" || axis == "GamepadR2")
        return std::clamp(static_cast<double>(level(axis)), 0.0, 1.0);
    return 0;
}

int whole(double v)
{
    const double r = std::floor(v + 0.5);
    return static_cast<int>(r == 0 ? 0 : r);
}

std::string slot(const Assignment& a, std::string_view name)
{
    const auto it = a.find(std::string(name));
    return it == a.end() ? std::string() : it->second;
}

} // namespace

const std::vector<std::string>& gamepadAxes()
{
    static const std::vector<std::string> axes = {"GamepadLStickX", "GamepadLStickY", "GamepadRStickX", "GamepadRStickY", "GamepadL2", "GamepadR2"};
    return axes;
}

const std::vector<std::string>& gamepadButtons()
{
    static const std::vector<std::string> buttons = {"GamepadFaceDown", "GamepadFaceRight", "GamepadFaceLeft", "GamepadFaceUp",
                                                     "GamepadDpadUp",   "GamepadDpadDown",  "GamepadDpadLeft", "GamepadDpadRight",
                                                     "GamepadL1",       "GamepadR1",        "GamepadL2",       "GamepadR2",
                                                     "GamepadL3",       "GamepadR3",        "GamepadStart",    "GamepadBack"};
    return buttons;
}

std::vector<std::string> keySlots(const Widget& w, const Assignment& assignment)
{
    const std::string kind = w.kind();
    if (kind == "button" || kind == "switch")
        return {"key"};
    if (kind == "slider")
        return {"less", "more"};
    if (kind == "joystick")
    {
        const std::string keys = slot(assignment, "keys");
        if (keys == "x")
            return {"left", "right"};
        if (keys == "y")
            return {"down", "up"};
        if (keys == "xy")
            return {"up", "down", "left", "right"};
    }
    return {};
}

std::map<std::string, std::vector<std::string>> assignedKeys(const Layout& layout, const Assignments& assignments)
{
    std::map<std::string, std::vector<std::string>> out;
    for (const Widget& w : layout.widgets)
    {
        const auto a = assignments.find(w.uid());
        if (a == assignments.end())
            continue;
        for (const std::string& s : keySlots(w, a->second))
            if (const std::string key = slot(a->second, s); !key.empty())
            {
                std::vector<std::string>& users = out[key];
                if (std::ranges::find(users, w.uid()) == users.end())
                    users.push_back(w.uid());
            }
    }
    return out;
}

// ── Store ────────────────────────────────────────────────────────────────────────────────────

InputStore::InputStore(std::filesystem::path file) : m_file(std::move(file))
{
    const base::Result<Json> read = base::readJsonFile(m_file);
    if (!read || !read->is_object())
        return;
    for (const auto& [layout, widgets] : read->items())
    {
        if (!widgets.is_object())
            continue;
        for (const auto& [uid, slots] : widgets.items())
        {
            if (!slots.is_object())
                continue;
            Assignment a;
            for (const auto& [name, input] : slots.items())
                if (input.is_string() && !input.get<std::string>().empty())
                    a[name] = input.get<std::string>();
            if (!a.empty())
                m_layouts[layout][uid] = std::move(a);
        }
    }
}

const Assignments& InputStore::of(const std::string& layoutKey) const
{
    static const Assignments kNone;
    const auto it = m_layouts.find(layoutKey);
    return it == m_layouts.end() ? kNone : it->second;
}

void InputStore::set(const std::string& layoutKey, const std::string& uid, Assignment assignment)
{
    std::erase_if(assignment, [](const auto& entry) { return entry.second.empty(); });
    Assignments& layout = m_layouts[layoutKey];
    const auto old = layout.find(uid);
    if (old == layout.end() ? assignment.empty() : old->second == assignment)
    {
        if (layout.empty())
            m_layouts.erase(layoutKey);
        return;
    }
    if (assignment.empty())
        layout.erase(uid);
    else
        layout[uid] = std::move(assignment);
    if (layout.empty())
        m_layouts.erase(layoutKey);
    save();
}

void InputStore::save() const
{
    Json j = Json::object();
    for (const auto& [layout, widgets] : m_layouts)
        for (const auto& [uid, a] : widgets)
            for (const auto& [name, input] : a)
                j[layout][uid][name] = input;
    if (const base::Result<> written = base::writeJsonFile(m_file, j); !written)
        base::log::warning("remote controller keys not saved: {}", written.error().detail);
}

// ── Mapper ───────────────────────────────────────────────────────────────────────────────────

bool InputMapper::holding() const
{
    return std::ranges::any_of(m_held, [](const auto& entry) {
        const Held& h = entry.second;
        return h.down || h.direction != 0 || (h.axis && *h.axis != 0) || (h.stick && *h.stick != std::pair{0, 0});
    });
}

bool InputMapper::repeating() const
{
    return std::ranges::any_of(m_held, [](const auto& entry) { return entry.second.direction != 0; });
}

std::vector<InputMapper::Change> InputMapper::update(const Layout& layout, const Assignments& assignments, const InputLevel& level, bool active,
                                                     double now, const std::map<std::string, Json>* values)
{
    std::vector<Change> out;
    const InputLevel none = [](std::string_view) { return 0.0f; };
    const InputLevel& in = active ? level : none;
    const auto valueOf = [&](const std::string& name) -> const Json* {
        if (!values)
            return nullptr;
        const auto it = values->find(name);
        return it == values->end() ? nullptr : &it->second;
    };
    std::map<std::string, Held> held;
    for (const Widget& w : layout.widgets)
    {
        const auto found = assignments.find(w.uid());
        if (found == assignments.end())
            continue;
        const Assignment& a = found->second;
        Held h = m_held.contains(w.uid()) ? m_held.at(w.uid()) : Held{};
        const std::string kind = w.kind();
        const std::string name = w.name();
        if (kind == "button")
        {
            const bool down = isDown(in, a, "key") || isDown(in, a, "pad");
            if (down != h.down)
                out.push_back({name, down, false});
            h.down = down;
        }
        else if (kind == "switch")
        {
            const bool down = isDown(in, a, "key") || isDown(in, a, "pad");
            if (down && !h.down)
            {
                const Json* v = valueOf(name);
                out.push_back({name, !(v && *v == Json(true)), false});
            }
            h.down = down;
        }
        else if (kind == "slider")
        {
            const double min = w.numberOr("min", -100);
            const double max = w.numberOr("max", 100);
            const bool isFloat = w.text("valueType") == "float";
            const double step = w.numberOr("step", isFloat ? 0.1 : 1);
            const double initial = w.numberOr("initial", 0);
            const bool springBack = w.at("springBack") == Json(true);
            const Json* v = valueOf(name);
            const double current = v ? numberOf(*v, initial) : initial;
            const int direction = (isDown(in, a, "more") || isDown(in, a, "padMore") ? 1 : 0) - (isDown(in, a, "less") || isDown(in, a, "padLess") ? 1 : 0);
            const auto stepTo = [&](bool merge) {
                out.push_back({name, base::jsonNumber(quantize(current + direction * step, min, max, step, isFloat)), merge});
            };
            if (direction != 0 && direction != h.direction)
            {
                stepTo(false);
                h.next = now + kRepeatDelay;
            }
            else if (direction != 0 && now >= h.next)
            {
                stepTo(true);
                h.next = std::max(h.next + kRepeatRate, now - kRepeatRate);
            }
            else if (direction == 0 && h.direction != 0 && springBack)
                out.push_back({name, base::jsonNumber(initial), false});
            h.direction = direction;
            // The axis: from the start value towards max (pushed, pulled) or min.
            if (const std::string axis = slot(a, "axis"); !axis.empty())
            {
                const double f = std::clamp(axisLevel(in, axis), -1.0, 1.0);
                // Seen for the first time at rest: the slider stays where it is.
                if (!h.axis)
                    h.axis = 0.0;
                if (std::abs(f - *h.axis) > 0.005 || (f == 0 && *h.axis != 0))
                {
                    const double raw = f >= 0 ? initial + f * (max - initial) : initial + f * (initial - min);
                    out.push_back({name, base::jsonNumber(f == 0 ? initial : quantize(raw, min, max, step, isFloat)), f != 0});
                    h.axis = f;
                }
            }
        }
        else if (kind == "joystick")
        {
            const std::string keys = slot(a, "keys");
            const bool useX = keys == "x" || keys == "xy";
            const bool useY = keys == "y" || keys == "xy";
            double x = useX ? (isDown(in, a, "right") ? 1 : 0) - (isDown(in, a, "left") ? 1 : 0) : 0;
            double y = useY ? (isDown(in, a, "up") ? 1 : 0) - (isDown(in, a, "down") ? 1 : 0) : 0;
            if (x == 0 && y == 0)
            {
                const std::string stick = slot(a, "stick");
                if (stick == "left" || stick == "right")
                {
                    const std::string side = stick == "left" ? "L" : "R";
                    x = axisLevel(in, "Gamepad" + side + "StickX");
                    y = axisLevel(in, "Gamepad" + side + "StickY");
                }
            }
            // Within the circle, as the pointer is.
            if (const double length = std::hypot(x, y); length > 1)
            {
                x /= length;
                y /= length;
            }
            const double range = w.numberOr("max", 100);
            const std::pair<int, int> now2{whole(x * range), whole(y * range)};
            if (!h.stick)
                h.stick = std::pair{0, 0};
            if (now2 != *h.stick)
            {
                const auto [nx, ny] = joystickNames(name);
                const bool rest = now2 == std::pair{0, 0};
                out.push_back({nx, now2.first, !rest});
                out.push_back({ny, now2.second, !rest});
                h.stick = now2;
            }
        }
        held[w.uid()] = h;
    }
    m_held = std::move(held);
    return out;
}

} // namespace b2op::remote
