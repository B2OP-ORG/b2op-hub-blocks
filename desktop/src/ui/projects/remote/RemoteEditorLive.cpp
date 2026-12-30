// The remote controller as it is used (widgets.tsx in run mode): sliders and joysticks follow the
// pointer, switches toggle, buttons are held, text inputs take typing in a field over the widget.
// Focused widgets take the web app's keys. Preview keeps the values here and sends nothing; run
// mode shows and sets the values of a hub's remote::Sessions entry.

#include "RemoteEditor.h"
#include "RemoteWidgets.h"

#include "projects/ProjectUi.h"

#include "base/JsValue.h"
#include "i18n/Translations.h"
#include "ui/FramePacer.h"
#include "ui/Look.h"
#include "ui/Touch.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace b2op::ui
{

using base::Json;
using i18n::tr;
using remote::Vec;
using remote::Widget;

namespace
{

constexpr double kInset = 3;
constexpr std::size_t kMaxText = 255;

bool inside(const remote::Box& b, Vec p)
{
    return b.w > 0 && b.h > 0 && p.x >= b.x && p.y >= b.y && p.x <= b.x + b.w && p.y <= b.y + b.h;
}

double stepOf(const Widget& w)
{
    return w.numberOr("step", w.text("valueType") == "float" ? 0.1 : 1);
}

/// An ImGui key by its name ("W", "Space", "GamepadFaceDown"); ImGuiKey_None for none.
ImGuiKey keyNamed(std::string_view name)
{
    static const std::map<std::string, ImGuiKey, std::less<>> keys = [] {
        std::map<std::string, ImGuiKey, std::less<>> out;
        for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
            out.emplace(ImGui::GetKeyName(static_cast<ImGuiKey>(k)), static_cast<ImGuiKey>(k));
        return out;
    }();
    const auto it = keys.find(name);
    return it == keys.end() ? ImGuiKey_None : it->second;
}

/// Cut to whole UTF-8 characters.
void limitText(std::string& text, std::size_t bytes)
{
    if (text.size() <= bytes)
        return;
    text.resize(bytes);
    while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80)
        text.pop_back();
    if (!text.empty() && (static_cast<unsigned char>(text.back()) & 0x80))
        text.pop_back();
}

} // namespace

// ── Values ───────────────────────────────────────────────────────────────────────────────────

void RemoteEditor::setPreview(bool preview)
{
    if (preview == m_preview || (preview && isLive()))
        return;
    m_preview = preview;
    m_drag = Drag::None;
    m_dragLayout.reset();
    m_grip.reset();
    m_fingerGrips.clear();
    m_mapper.reset();
    m_backgroundPan = false;
    m_focusedWidget.clear();
    m_editingText.clear();
    m_heldKey.reset();
    m_previewValues.clear();
    if (!preview || !m_layout)
        return;
    m_selection.clear();
    for (const Widget& w : m_layout->widgets)
        for (const remote::Symbol& s : remote::widgetSymbols(w, m_path))
            if (s.role == "control")
                m_previewValues[s.name] = remote::initialValue(s, &w);
}

// ── Run mode ─────────────────────────────────────────────────────────────────────────────────

void RemoteEditor::followSessions()
{
    const remote::Sessions& sessions = m_ui.remoteSessions();
    std::vector<std::string> keys;
    if (!m_path.empty())
        keys = sessions.liveOn(m_project, m_path);
    const std::string shown = keys.empty() ? std::string() : std::ranges::find(keys, m_viewKey) != keys.end() ? m_viewKey : keys.front();
    if (shown != m_shownKey)
    {
        // What the pointer or a key holds on the hub shown so far goes back to rest there.
        if (isLive())
            releaseControls();
        m_grip.reset();
        m_fingerGrips.clear();
        m_mapper.reset();
        m_heldKey.reset();
        m_backgroundPan = false;
        m_focusedWidget.clear();
        m_editingText.clear();
        // A program started: leave preview, so the view returns to edit mode when it ends.
        if (!isLive() && !shown.empty())
        {
            setPreview(false);
            m_drag = Drag::None;
            m_dragLayout.reset();
            m_rotateLabel.reset();
            m_selection.clear();
        }
        m_shownKey = shown;
    }
    m_liveKeys = std::move(keys);
    m_phase = m_shownKey.empty() ? remote::Phase::Idle : sessions.of(m_shownKey).phase;
}

void RemoteEditor::showHub(const std::string& key)
{
    m_viewKey = key;
    followSessions();
}

const std::map<std::string, Json>* RemoteEditor::values() const
{
    if (m_preview)
        return &m_previewValues;
    if (isLive())
        return &m_ui.remoteSessions().of(m_shownKey).values;
    return nullptr;
}

void RemoteEditor::setControl(const std::string& name, Json value, bool merge)
{
    if (isLive())
    {
        m_ui.remoteSessions().setControl(m_shownKey, name, std::move(value), merge);
        return;
    }
    if (!m_preview)
        return;
    const auto it = m_previewValues.find(name);
    if (it != m_previewValues.end() && it->second == value)
        return;
    m_previewValues[name] = std::move(value);
}

std::optional<Json> RemoteEditor::indicatorValue(const Widget& w) const
{
    if (!remote::isIndicator(w.kind()))
        return std::nullopt;
    if (m_preview)
        return remote::previewIndicatorValue(w);
    if (isLive())
        if (const remote::ProgramMessage* m = remote::messageByName(m_ui.remoteSessions().of(m_shownKey), w.name()))
            return m->value;
    return std::nullopt;
}

void RemoteEditor::releaseControls()
{
    m_grip.reset();
    m_fingerGrips.clear();
    m_mapper.reset();
    m_heldKey.reset();
    if (!m_layout)
        return;
    for (const Widget& w : m_layout->widgets)
        for (auto& [name, value] : remote::restValues(w))
            setControl(name, std::move(value), false);
}

// ── Pointer ──────────────────────────────────────────────────────────────────────────────────

RemoteEditor::Grip RemoteEditor::controlAt(ImVec2 mouse) const
{
    if (!m_layout)
        return {};
    const Vec p = toLayout(mouse);
    const Widget* w = remote::widgetAt(*m_layout, p);
    if (!w || remote::isIndicator(w->kind()))
        return {};
    RemoteWidgetLook look;
    look.showing = true;
    look.values = values();
    const RemoteParts parts = remoteParts(*w, look, m_view.factor());
    const Vec up = toUpright(*w, p);
    const std::string kind = w->kind();
    if (kind == "text_input")
    {
        if (inside(parts.control, up))
            return {w->uid(), Hold::Field};
        if (inside(parts.send, up))
            return {w->uid(), Hold::Send};
        return {};
    }
    if (!inside(parts.control, up))
        return {};
    const Hold hold = kind == "slider" ? Hold::Slider : kind == "switch" ? Hold::Switch : kind == "button" ? Hold::Button : Hold::Joystick;
    return {w->uid(), hold};
}

void RemoteEditor::dragControl(const Widget& w, Hold hold, ImVec2 mouse)
{
    RemoteWidgetLook look;
    look.showing = true;
    look.values = values();
    const RemoteParts parts = remoteParts(w, look, m_view.factor());
    const Vec up = toUpright(w, toLayout(mouse));
    const remote::Box c = parts.control;
    if (hold == Hold::Slider)
    {
        // Along the track, from the knob's middle at one end to the other.
        const double min = w.numberOr("min", -100);
        const double max = w.numberOr("max", 100);
        const double d = std::min(c.w, c.h) - kInset * 2;
        const double length = parts.vertical ? c.h : c.w;
        const double usable = length - kInset * 2 - d;
        const double along = parts.vertical ? c.y + c.h - up.y : up.x - c.x;
        const double f = usable > 0 ? (along - kInset - d / 2) / usable : 0;
        const double raw = min + std::clamp(f, 0.0, 1.0) * (max - min);
        setControl(w.name(), base::jsonNumber(remote::quantize(raw, min, max, stepOf(w), w.text("valueType") == "float")), true);
    }
    else if (hold == Hold::Joystick)
    {
        const double half = c.w / 2;
        if (half <= 0)
            return;
        double dx = (up.x - (c.x + half)) / half;
        double dy = -(up.y - (c.y + half)) / half;
        const double length = std::hypot(dx, dy);
        if (length > 1)
        {
            dx /= length;
            dy /= length;
        }
        const double range = w.numberOr("max", 100);
        const auto [x, y] = remote::joystickNames(w.name());
        const auto round = [](double v) {
            const double r = std::floor(v + 0.5);
            return static_cast<int>(r == 0 ? 0 : r);
        };
        setControl(x, round(dx * range), true);
        setControl(y, round(dy * range), true);
    }
}

void RemoteEditor::releaseGrip(Grip grip, bool over)
{
    if (!m_layout)
        return;
    const Widget* w = m_layout->find(grip.uid);
    if (!w)
        return;
    switch (grip.hold)
    {
    case Hold::Slider:
        if (w->at("springBack") == Json(true))
            setControl(w->name(), base::jsonNumber(w->numberOr("initial", 0)), false);
        break;
    case Hold::Button:
        setControl(w->name(), false, false);
        break;
    case Hold::Joystick: {
        const auto [x, y] = remote::joystickNames(w->name());
        setControl(x, 0, false);
        setControl(y, 0, false);
        break;
    }
    case Hold::Switch:
        if (over)
        {
            const std::map<std::string, Json>* v = values();
            const bool on = v && v->contains(w->name()) && v->at(w->name()) == Json(true);
            setControl(w->name(), !on, false);
        }
        break;
    case Hold::Send:
        if (over)
            setControl(w->name(), m_drafts[w->uid()], false);
        break;
    case Hold::Field:
    case Hold::None:
        break;
    }
}

void RemoteEditor::handleLive(bool hovered, bool active)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (hovered && !m_grip && !m_backgroundPan && controlAt(io.MousePos).hold != Hold::None)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    // A touchscreen's fingers come one by one (handleFingers()); the mouse SDL makes of the
    // first one is left alone.
    const bool touchMouse = io.MouseSource == ImGuiMouseSource_TouchScreen;
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_view.isPanning() && !touchMouse)
    {
        const Grip grip = controlAt(io.MousePos);
        if (grip.hold == Hold::None)
        {
            // The background: a drag pans, a click takes the focus away.
            m_backgroundPan = true;
            m_focusedWidget.clear();
            m_editingText.clear();
        }
        else
        {
            m_grip = grip;
            m_focusedWidget = grip.uid;
            if (grip.hold == Hold::Field || (grip.hold == Hold::Send && m_editingText == grip.uid))
            {
                // Send keeps the typing going, as Enter does.
                m_editingText = grip.uid;
                m_focusText = true;
            }
            else if (m_editingText != grip.uid)
                m_editingText.clear();
            if (const Widget* w = m_layout->find(grip.uid))
            {
                if (grip.hold == Hold::Button)
                    setControl(w->name(), true, false);
                else
                    dragControl(*w, grip.hold, io.MousePos);
            }
        }
    }
    if (m_view.isPanning() && m_grip)
        releaseGrip(*std::exchange(m_grip, std::nullopt), false);
    if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        if (m_backgroundPan)
            m_view.scrollBy({-io.MouseDelta.x, -io.MouseDelta.y});
        else if (m_grip && (m_grip->hold == Hold::Slider || m_grip->hold == Hold::Joystick))
            if (const Widget* w = m_layout->find(m_grip->uid))
                dragControl(*w, m_grip->hold, io.MousePos);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        if (m_grip)
        {
            const Grip now = controlAt(io.MousePos);
            const Grip held = *std::exchange(m_grip, std::nullopt);
            releaseGrip(held, now.uid == held.uid && now.hold == held.hold);
        }
        m_backgroundPan = false;
    }
}

void RemoteEditor::hidden()
{
    if (takesInput() && (m_grip || !m_fingerGrips.empty() || m_heldKey || m_mapper.holding()))
        releaseControls();
}

// ── Fingers ──────────────────────────────────────────────────────────────────────────────────

void RemoteEditor::handleFingers(const ImRect& canvas)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const std::vector<Finger>& now = fingers();
    // Fingers gone without an end (the window changed): let go.
    for (auto it = m_fingerGrips.begin(); it != m_fingerGrips.end();)
    {
        if (std::ranges::any_of(now, [&](const Finger& f) { return f.id == it->first; }))
        {
            ++it;
            continue;
        }
        const Grip grip = it->second.grip;
        it = m_fingerGrips.erase(it);
        if (grip.hold != Hold::None)
            releaseGrip(grip, false);
    }
    for (const Finger& f : now)
    {
        auto held = m_fingerGrips.find(f.id);
        if (f.began && held == m_fingerGrips.end())
        {
            // On the canvas only, not under something in front of it (a menu, a part).
            ImGuiWindow* hovered = nullptr;
            ImGuiWindow* under = nullptr;
            ImGui::FindHoveredWindowEx(f.pos, false, &hovered, &under);
            if (!canvas.Contains(f.pos) || hovered != window || ImGui::GetTopMostPopupModal())
                continue;
            Grip grip = controlAt(f.pos);
            // A control held by another finger or the mouse stays with it.
            if (grip.hold != Hold::None && ((m_grip && m_grip->uid == grip.uid) ||
                                            std::ranges::any_of(m_fingerGrips, [&](const auto& g) { return g.second.grip.uid == grip.uid; })))
                grip = {};
            held = m_fingerGrips.emplace(f.id, FingerGrip{grip, f.pos}).first;
            if (grip.hold != Hold::None)
            {
                m_focusedWidget = grip.uid;
                if (grip.hold == Hold::Field || (grip.hold == Hold::Send && m_editingText == grip.uid))
                {
                    m_editingText = grip.uid;
                    m_focusText = true;
                }
                else if (m_editingText != grip.uid)
                    m_editingText.clear();
                if (const Widget* w = m_layout->find(grip.uid))
                {
                    if (grip.hold == Hold::Button)
                        setControl(w->name(), true, false);
                    else
                        dragControl(*w, grip.hold, f.pos);
                }
            }
        }
        if (held == m_fingerGrips.end())
            continue;
        FingerGrip& fg = held->second;
        if (fg.grip.hold == Hold::None)
            m_view.scrollBy({fg.last.x - f.pos.x, fg.last.y - f.pos.y});
        else if (!f.began && (fg.grip.hold == Hold::Slider || fg.grip.hold == Hold::Joystick))
            if (const Widget* w = m_layout->find(fg.grip.uid))
                dragControl(*w, fg.grip.hold, f.pos);
        fg.last = f.pos;
        if (f.ended)
        {
            const Grip grip = fg.grip;
            m_fingerGrips.erase(held);
            if (grip.hold != Hold::None)
            {
                const Grip at = controlAt(f.pos);
                releaseGrip(grip, !f.cancelled && at.uid == grip.uid && at.hold == grip.hold);
            }
        }
    }
}

// ── Keyboard and gamepad assignments ─────────────────────────────────────────────────────────

remote::Assignment RemoteEditor::assignment(const std::string& uid) const
{
    const remote::Assignments& all = m_ui.remoteInputs().of(m_stateKey);
    const auto it = all.find(uid);
    return it == all.end() ? remote::Assignment{} : it->second;
}

void RemoteEditor::assign(const std::string& uid, const std::string& slot, const std::string& input)
{
    if (m_stateKey.empty())
        return;
    remote::Assignment a = assignment(uid);
    a[slot] = input;
    m_ui.remoteInputs().set(m_stateKey, uid, std::move(a));
}

bool RemoteEditor::keyBound(ImGuiKey key) const
{
    return m_boundKeys.contains(ImGui::GetKeyName(key));
}

void RemoteEditor::applyInputs()
{
    const remote::Assignments& assignments = m_ui.remoteInputs().of(m_stateKey);
    m_boundKeys = remote::assignedKeys(*m_layout, assignments);
    if (assignments.empty())
    {
        m_mapper.reset();
        return;
    }
    // Only while the controller has the focus and no text field takes the keys.
    const bool active = m_focused && !ImGui::GetIO().WantTextInput && m_editingText.empty();
    const remote::InputLevel level = [](std::string_view name) {
        const ImGuiKey key = keyNamed(name);
        return key == ImGuiKey_None ? 0.0f : ImGui::GetKeyData(key)->AnalogValue;
    };
    for (remote::InputMapper::Change& c : m_mapper.update(*m_layout, assignments, level, active, ImGui::GetTime(), values()))
        setControl(c.name, std::move(c.value), c.merge);
    if (m_mapper.repeating())
        wantFrameIn(remote::InputMapper::kRepeatRate);
}

// ── Keys ─────────────────────────────────────────────────────────────────────────────────────

void RemoteEditor::liveKeys()
{
    const ImGuiIO& io = ImGui::GetIO();
    const Widget* w = m_layout && !m_focusedWidget.empty() ? m_layout->find(m_focusedWidget) : nullptr;
    if (!w)
    {
        m_heldKey.reset();
        return;
    }
    const std::string kind = w->kind();
    const std::string name = w->name();
    // Keys assigned to controls are theirs.
    const auto pressed = [this](ImGuiKey key, bool repeat = true) { return !keyBound(key) && ImGui::IsKeyPressed(key, repeat); };
    // A key held on a widget is let go also when the focus moved meanwhile (or the release came
    // while the program restarted).
    if (m_heldKey && !ImGui::IsKeyDown(*m_heldKey))
    {
        m_heldKey.reset();
        if (kind == "button")
            setControl(name, false, false);
        else if (kind == "slider" && w->at("springBack") == Json(true))
            setControl(name, base::jsonNumber(w->numberOr("initial", 0)), false);
    }
    if (!m_focused || io.WantTextInput || io.KeyCtrl)
        return;
    if (pressed(ImGuiKey_Escape, false))
    {
        releaseControls();
        m_focusedWidget.clear();
        return;
    }
    const bool press = pressed(ImGuiKey_Space, false) || pressed(ImGuiKey_Enter, false) ||
                       pressed(ImGuiKey_KeypadEnter, false);
    if (kind == "button" && press)
    {
        setControl(name, true, false);
        m_heldKey = pressed(ImGuiKey_Space, false) ? ImGuiKey_Space : pressed(ImGuiKey_Enter, false) ? ImGuiKey_Enter : ImGuiKey_KeypadEnter;
    }
    else if (kind == "switch" && press)
    {
        const std::map<std::string, Json>* v = values();
        setControl(name, !(v && v->contains(name) && v->at(name) == Json(true)), false);
    }
    else if (kind == "slider")
    {
        const double min = w->numberOr("min", -100);
        const double max = w->numberOr("max", 100);
        const double step = stepOf(*w);
        const double big = std::max(step, (max - min) / 10);
        const std::map<std::string, Json>* v = values();
        const double now = remote::numberOf(v && v->contains(name) ? v->at(name) : Json(), w->numberOr("initial", 0));
        const std::pair<ImGuiKey, double> keys[] = {{ImGuiKey_RightArrow, now + step}, {ImGuiKey_UpArrow, now + step}, {ImGuiKey_LeftArrow, now - step},
                                                    {ImGuiKey_DownArrow, now - step},  {ImGuiKey_PageUp, now + big},  {ImGuiKey_PageDown, now - big},
                                                    {ImGuiKey_Home, min},             {ImGuiKey_End, max}};
        for (const auto& [key, target] : keys)
            if (pressed(key))
            {
                setControl(name, base::jsonNumber(remote::quantize(target, min, max, step, w->text("valueType") == "float")), false);
                m_heldKey = key;
                break;
            }
    }
}

// ── Text inputs ──────────────────────────────────────────────────────────────────────────────

void RemoteEditor::drawTextField()
{
    const Widget* w = m_layout && !m_editingText.empty() ? m_layout->find(m_editingText) : nullptr;
    if (!w)
    {
        m_editingText.clear();
        return;
    }
    const float factor = m_view.factor();
    RemoteWidgetLook look;
    look.showing = true;
    look.values = values();
    const RemoteParts parts = remoteParts(*w, look, factor);
    const remote::Box c = parts.control;
    // Upright cards: exactly over the field; turned ones: upright at its middle.
    const ImVec2 middle = toScreen(fromUpright(*w, {c.x + c.w / 2, c.y + c.h / 2}));
    const ImVec2 size{static_cast<float>(c.w) * factor, static_cast<float>(c.h) * factor};
    const ImVec2 at{std::round(middle.x - size.x / 2), std::round(middle.y - size.y / 2)};
    // Whole pixels, as all text on the canvas (see RemoteWidgets.cpp).
    const float fontSize = std::max(6.0f, std::round(15 * factor));
    ImGui::SetCursorScreenPos(at);
    ImGui::PushFont(fonts().regular, fontSize);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10 * factor, std::max(0.0f, (size.y - fontSize) / 2)});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8 * factor);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, palette().inputBg);
    ImGui::PushStyleColor(ImGuiCol_Border, palette().accent);
    ImGui::SetNextItemWidth(size.x);
    // Asked for by a click on the field or on Send: the field takes the keys (again).
    const bool refocus = m_focusText;
    if (m_focusText)
    {
        ImGui::SetKeyboardFocusHere();
        m_focusText = false;
    }
    std::string& draft = m_drafts[w->uid()];
    const std::map<std::string, Json>* v = values();
    const Json sent = v && v->contains(w->name()) ? v->at(w->name()) : Json();
    const std::string hint = sent.is_string() && !sent.get<std::string>().empty() ? tr("remote.sent", {{"value", sent.get<std::string>()}}) : tr("remote.typeEnter");
    const bool entered = ImGui::InputTextWithHint("##remote-text", hint.c_str(), &draft, ImGuiInputTextFlags_EnterReturnsTrue);
    limitText(draft, kMaxText);
    const bool escape = ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    const bool left = ImGui::IsItemDeactivated();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    if (entered)
    {
        setControl(w->name(), draft, false);
        m_focusText = true; // Enter keeps typing
    }
    else if (escape || (left && !refocus))
        m_editingText.clear();
}

} // namespace b2op::ui
