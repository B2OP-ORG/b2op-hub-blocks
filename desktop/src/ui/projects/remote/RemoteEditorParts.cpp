// The remote controller editor's parts: the dock space they live in (its arrangement shared by
// all remote tabs, see SceneEditorState), the palette and the properties (a port of the web
// app's RemoteProperties.tsx and LayoutProperties.tsx).

#include "RemoteEditor.h"
#include "RemoteWidgets.h"

#include "projects/ProjectUi.h"

#include "base/JsValue.h"
#include "base/Strings.h"
#include "device/DeviceManager.h"
#include "i18n/Translations.h"
#include "project/Paths.h"
#include "project/Workbench.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

namespace b2op::ui
{

using base::Json;
using i18n::tr;
using remote::Widget;

namespace
{

std::string partWindow(const std::string& part, const std::string& documentId)
{
    return tr("desktop.remote.parts." + part) + "###remote-" + part + "-" + documentId;
}

/// Two fields side by side.
void pair(const std::function<void()>& a, const std::function<void()>& b)
{
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float half = std::floor((ImGui::GetContentRegionAvail().x - spacing) / 2);
    const float y = ImGui::GetCursorPosY();
    ImGui::BeginGroup();
    ImGui::PushID("a");
    ImGui::SetNextItemWidth(half);
    a();
    ImGui::PopID();
    ImGui::EndGroup();
    ImGui::SameLine();
    ImGui::SetCursorPosY(y);
    ImGui::BeginGroup();
    ImGui::PushID("b");
    ImGui::SetNextItemWidth(half);
    b();
    ImGui::PopID();
    ImGui::EndGroup();
}

/// A box with example Python and a button that copies it.
void codeUsage(const std::string& code)
{
    sectionTitle(tr("desktop.scene.inPython"));
    ImGui::PushFont(fonts().code, kSmallTextSize);
    ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
    ImGui::TextUnformatted(code.c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
    if (button(tr("desktop.blocks.copy"), {.small = true}))
        ImGui::SetClipboardText(code.c_str());
}

void note(const std::string& text, ImU32 colour)
{
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

bool group(const char* id, const std::string& title)
{
    ImGui::PushID(id);
    const bool open = ImGui::CollapsingHeader((title + "###" + id).c_str(), ImGuiTreeNodeFlags_DefaultOpen);
    ImGui::PopID();
    return open;
}

std::string hexOf(ImU32 c)
{
    char text[8];
    std::snprintf(text, sizeof text, "#%02x%02x%02x", static_cast<unsigned>(c & 0xFF), static_cast<unsigned>((c >> 8) & 0xFF),
                  static_cast<unsigned>((c >> 16) & 0xFF));
    return text;
}

} // namespace

// ── Dock space ───────────────────────────────────────────────────────────────────────────────

void RemoteEditor::drawParts(const std::string& id)
{
    SceneEditorState& state = m_ui.remoteState();
    const PartsDock::Name name = [&id](const std::string& part) { return partWindow(part, id); };
    const ImVec2 size{std::max(ImGui::GetContentRegionAvail().x, 1.0f), std::max(ImGui::GetContentRegionAvail().y, 1.0f)};
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImGuiWindowClass& parts = m_dock.draw(state, "remotedock-" + id, size, name);
    if (const ImGuiDockNode* central = m_dock.central())
    {
        ImGui::SetCursorScreenPos(central->Pos);
        drawCanvas({std::max(1.0f, central->Size.x), std::max(1.0f, central->Size.y)});
    }
    ImGui::SetCursorScreenPos({start.x, start.y + size.y});
    ImGui::Dummy({0, 0});

    bool focused = m_canvasFocused;
    for (const std::string& part : state.parts())
    {
        if (!state.isOpen(part))
            continue;
        ImGui::SetNextWindowClass(&parts);
        bool open = true;
        const std::string window = name(part);
        if (ImGui::Begin(window.c_str(), &open, ImGuiWindowFlags_NoFocusOnAppearing))
        {
            focused = focused || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
            if (isLive() && part == "palette")
                richText(tr("remote.liveHint"), {.colour = palette().dimText});
            else if (isShowing())
                helpText(tr(part == "palette" ? "remote.previewHint" : "sceneEditor.editModeOnly"));
            else if (part == "palette")
                drawPalette();
            else
                drawProperties();
        }
        ImGui::End();
        if (!open)
            state.setOpen(part, false);
    }
    m_focused = focused;
    m_dock.read(state, name);
    handleKeys();
}

// ── Palette ──────────────────────────────────────────────────────────────────────────────────

void RemoteEditor::drawPalette()
{
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const struct
    {
        const char* title;
        bool indicators;
    } categories[] = {{"remote.controls", false}, {"remote.indicators", true}};
    for (const auto& category : categories)
    {
        sectionTitle(tr(category.title));
        float lineLeft = ImGui::GetContentRegionAvail().x;
        bool firstInLine = true;
        for (const std::string& kind : remote::widgetKinds())
        {
            if (remote::isIndicator(kind) != category.indicators)
                continue;
            const std::string label = std::string(remoteKindIcon(kind)) + "  " + remoteKindLabel(kind);
            const float w = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
            if (!firstInLine && w + spacing <= lineLeft)
            {
                ImGui::SameLine();
                lineLeft -= w + spacing;
            }
            else
                lineLeft = ImGui::GetContentRegionAvail().x - w;
            firstInLine = false;
            ImGui::BeginDisabled(m_readOnly);
            if (ImGui::Button((label + "##" + kind).c_str()))
                addFromPalette(kind);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                tooltip(tr("remote.paletteHint", {{"hint", tr("remote.hints." + kind)}}));
            if (!m_readOnly && ImGui::BeginDragDropSource())
            {
                ImGui::SetDragDropPayload("B2OP_REMOTE_KIND", kind.data(), kind.size());
                ImGui::TextUnformatted(label.c_str());
                ImGui::EndDragDropSource();
            }
        }
        ImGui::Spacing();
    }
}

// ── Properties ───────────────────────────────────────────────────────────────────────────────

void RemoteEditor::drawProperties()
{
    if (!m_layout)
        return;
    // A copy: a change below replaces the layout.
    const remote::Layout layout = *m_layout;
    std::vector<const Widget*> sel;
    for (const Widget& w : layout.widgets)
        if (m_selection.contains(w.uid()))
            sel.push_back(&w);
    if (sel.empty())
    {
        drawLayoutProperties();
        return;
    }
    if (sel.size() == 1)
    {
        drawWidgetProperties(*sel.front());
        return;
    }
    // Several: line them up, or delete them.
    ImGui::PushFont(fonts().bold, kTextSize);
    ImGui::TextUnformatted(tr("desktop.scene.selected", {{"count", static_cast<int>(sel.size())}}).c_str());
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::BeginDisabled(m_readOnly);
    sectionTitle(tr("desktop.remote.align.title"));
    const struct
    {
        remote::Align align;
        const char* id;
        const char* icon;
    } aligns[] = {{remote::Align::Left, "left", icons::kAlignStartVertical},  {remote::Align::Centre, "centre", icons::kAlignCenterVertical},
                  {remote::Align::Right, "right", icons::kAlignEndVertical},  {remote::Align::Top, "top", icons::kAlignStartHorizontal},
                  {remote::Align::Middle, "middle", icons::kAlignCenterHorizontal}, {remote::Align::Bottom, "bottom", icons::kAlignEndHorizontal}};
    bool firstAlign = true;
    for (const auto& a : aligns)
    {
        if (!firstAlign)
            ImGui::SameLine();
        firstAlign = false;
        if (iconButton(a.id, a.icon, tr(std::string("desktop.remote.align.") + a.id)))
            alignSelected(a.align);
    }
    ImGui::Spacing();
    if (button(tr("common.delete"), {.kind = ButtonKind::Danger}))
        deleteSelected();
    ImGui::EndDisabled();
}

void RemoteEditor::drawWidgetProperties(const Widget& w)
{
    const std::string kind = w.kind();
    const std::string uid = w.uid();
    const bool joystick = kind == "joystick";
    // Names and ids of the other widgets of the project (one id space on the hub).
    std::set<std::string> otherNames;
    std::set<int> otherIds;
    for (const remote::Symbol& s : m_symbols)
        if (!(s.uid == uid && s.file == m_path))
        {
            otherNames.insert(s.name);
            otherIds.insert(s.id);
        }
    std::vector<std::string> names{w.name()};
    if (joystick)
    {
        const auto [x, y] = remote::joystickNames(w.name());
        names = {x, y};
    }
    std::string nameError = remote::nameProblem(w.name(), kind);
    if (nameError.empty() && std::ranges::any_of(names, [&](const std::string& n) { return otherNames.contains(n); }))
        nameError = tr("remote.nameConflict");
    const int idY = static_cast<int>(w.numberOr("idY", w.id() + 1));
    std::vector<int> ids{w.id()};
    if (joystick)
        ids.push_back(idY);
    std::string idError;
    if (std::ranges::any_of(ids, [&](int i) { return otherIds.contains(i); }))
        idError = tr("remote.idConflict");
    else if (joystick && w.id() == idY)
        idError = tr("remote.joystickIds");
    const bool isInt = w.text("valueType") == "int";
    const auto set = [&](const Json& patch) { update(uid, patch); };
    const auto number = [](double v) { return base::jsonNumber(v == 0 ? 0 : v); };

    ImGui::PushFont(fonts().bold, kTextSize);
    ImGui::TextUnformatted(remoteKindLabel(kind).c_str());
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tr("desktop.remote.roles." + remote::roleOf(kind)).c_str());
    ImGui::Spacing();
    ImGui::BeginDisabled(m_readOnly);

    if (group("general", tr("props.general")))
    {
        std::string name = w.name();
        if (textField(tr(joystick ? "remote.nameJoystick" : "devices.info.name").c_str(), name))
            set({{"name", std::string(base::trim(name))}});
        if (!nameError.empty())
            fieldError(nameError);
        const auto idField = [&](const std::string& label, const char* key, double value) {
            double v = value;
            if (numberField((label + "##" + key).c_str(), v, {.min = 0, .max = 255}))
                set({{key, static_cast<int>(v)}});
        };
        if (joystick)
            pair([&] { idField(tr("remote.xId"), "id", w.id()); }, [&] { idField(tr("remote.yId"), "idY", idY); });
        else
            idField(tr("remote.id"), "id", w.id());
        if (!idError.empty())
            fieldError(idError);
    }

    if (group("layout", tr("props.layout")))
    {
        const auto num = [&](const std::string& label, const char* key, double value, double min) {
            double v = value;
            if (numberField((label + "##" + key).c_str(), v, {.min = min, .max = 1e6}))
                set({{key, number(v)}});
        };
        pair([&] { num("X", "x", w.x(), -1e6); }, [&] { num("Y", "y", w.y(), -1e6); });
        pair([&] { num(tr("props.width"), "w", w.w(), remote::kMinW); }, [&] { num(tr("props.height"), "h", w.h(), remote::kMinH); });
        double angle = w.angle();
        if (numberField(tr("props.rotation").c_str(), angle, {.min = -360, .max = 360}))
        {
            const double a = remote::normAngle(angle);
            set({{"angle", a != 0 ? number(a) : Json()}});
        }
    }

    const bool ranged = kind == "slider" || kind == "gauge";
    if ((ranged || kind == "display" || joystick) && group("value", tr("props.value")))
    {
        if (ranged)
        {
            std::string type = w.text("valueType").empty() ? "int" : w.text("valueType");
            const Option options[] = {{"int", tr("remote.typeInt")}, {"float", tr("remote.typeFloat")}};
            if (selectField(tr("props.chartType").c_str(), type, options))
                set({{"valueType", type}});
        }
        if (kind == "display")
        {
            std::string type = w.text("valueType").empty() ? "float" : w.text("valueType");
            const Option options[] = {{"int", "int"}, {"float", "float"}, {"bool", "bool"}, {"str", tr("remote.typeStr")}};
            if (selectField(tr("props.chartType").c_str(), type, options))
                set({{"valueType", type}});
        }
        const double step = isInt ? 1 : 0.1;
        const auto value = [&](const std::string& label, const char* key, double current, double min = -1e9) {
            double v = current;
            if (numberField((label + "##" + key).c_str(), v, {.min = min, .max = 1e9, .step = step}))
                set({{key, number(v)}});
        };
        if (ranged)
            pair([&] { value(tr("props.min"), "min", w.numberOr("min", 0)); }, [&] { value(tr("props.max"), "max", w.numberOr("max", 100)); });
        if (kind == "slider")
        {
            pair(
                [&] {
                    double v = w.numberOr("step", 1);
                    if (numberField((tr("remote.step") + "##step").c_str(), v, {.min = 0, .max = 1e9, .step = step}))
                        set({{"step", number(v != 0 ? v : step)}});
                },
                [&] { value(tr("remote.start"), "initial", w.numberOr("initial", 0)); });
            bool spring = w.at("springBack") == Json(true);
            if (checkField(tr("remote.springBack").c_str(), spring))
                set({{"springBack", spring}});
        }
        if (joystick)
        {
            double v = w.numberOr("max", 100);
            if (numberField(tr("remote.range").c_str(), v, {.min = 1, .max = 1e9}))
                set({{"max", number(v)}});
        }
    }

    if ((kind == "gauge" || kind == "led") && group("appearance", tr("props.appearance")))
    {
        if (kind == "gauge")
        {
            std::string style = w.text("style").empty() ? "bar" : w.text("style");
            const Option options[] = {{"bar", tr("scene.kinds.bar")}, {"dial", tr("remote.dial")}};
            if (selectField(tr("remote.style").c_str(), style, options))
                set({{"style", style}});
        }
        if (kind == "led")
        {
            std::optional<ImU32> colour = remoteLedColour(w);
            if (colourField(tr("remote.colour").c_str(), colour, true) && colour)
                set({{"color", hexOf(*colour)}});
        }
    }

    // Kept outside the file: also for projects open read-only.
    ImGui::EndDisabled();
    drawInputProperties(w);
    ImGui::BeginDisabled(m_readOnly);

    ImGui::Spacing();
    codeUsage(remote::widgetUsage(w, m_path));
    ImGui::Spacing();
    if (button(tr("common.delete"), {.kind = ButtonKind::Danger}))
        deleteSelected();
    ImGui::EndDisabled();
}

// ── Keyboard and gamepad ─────────────────────────────────────────────────────────────────────

void RemoteEditor::keyField(const Widget& w, const std::string& slot, const std::string& label)
{
    ImGui::PushID(slot.c_str());
    fieldLabel(label.c_str());
    const remote::Assignment a = assignment(w.uid());
    const auto found = a.find(slot);
    const std::string key = found == a.end() ? std::string() : found->second;
    const bool capturing = m_captureUid == w.uid() && m_captureSlot == slot;
    const float clearWidth = iconButtonWidth() + ImGui::GetStyle().ItemSpacing.x;
    const std::string text = capturing ? tr("desktop.remote.inputs.press") : key.empty() ? tr("desktop.remote.inputs.unset") : key;
    ImGui::PushStyleColor(ImGuiCol_Button, capturing ? palette().activeBg : ImGui::GetColorU32(ImGuiCol_FrameBg));
    // Not reachable with the keyboard: its keys are what it waits for.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (ImGui::Button((text + "###key").c_str(), {std::max(px(40), ImGui::GetContentRegionAvail().x - clearWidth), 0}))
    {
        if (capturing)
            m_captureSlot.clear();
        else
            captureKey(w.uid(), slot);
    }
    ImGui::PopItemFlag();
    ImGui::PopStyleColor();
    tooltip(tr("desktop.remote.inputs.pressTitle"));
    ImGui::SameLine();
    if (iconButton("clear", icons::kX, tr("desktop.remote.inputs.clear"), {.enabled = !key.empty()}))
        assign(w.uid(), slot, "");
    if (capturing)
    {
        // The first key pressed now; Esc cancels.
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            m_captureSlot.clear();
            m_captureEnded = true;
        }
        else
            for (int k = ImGuiKey_Keyboard_BEGIN; k < ImGuiKey_Keyboard_END; ++k)
                if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(k), false))
                {
                    assign(w.uid(), slot, ImGui::GetKeyName(static_cast<ImGuiKey>(k)));
                    m_captureSlot.clear();
                    m_captureEnded = true;
                    break;
                }
    }
    ImGui::PopID();
}

void RemoteEditor::drawInputProperties(const Widget& w)
{
    const std::string kind = w.kind();
    if (kind != "button" && kind != "switch" && kind != "slider" && kind != "joystick")
        return;
    if (!m_captureSlot.empty() && m_captureUid != w.uid())
        m_captureSlot.clear();
    if (!group("inputs", tr("desktop.remote.inputs.title")))
        return;
    const std::string uid = w.uid();
    const remote::Assignment a = assignment(uid);
    const auto get = [&](const std::string& slot) {
        const auto it = a.find(slot);
        return it == a.end() ? std::string() : it->second;
    };
    const auto select = [&](const char* slot, const std::string& label, const std::vector<std::string>& names, const std::string& texts) {
        std::string value = get(slot);
        std::vector<Option> options{{"", tr("desktop.remote.inputs.none")}};
        for (const std::string& n : names)
            options.push_back({n, tr(texts + n)});
        if (selectField((label + "##" + slot).c_str(), value, options))
            assign(uid, slot, value);
    };
    const std::string pads = "desktop.remote.inputs.pads.";
    if (kind == "button" || kind == "switch")
    {
        keyField(w, "key", tr("desktop.remote.inputs.key"));
        select("pad", tr("desktop.remote.inputs.gamepad"), remote::gamepadButtons(), pads);
    }
    else if (kind == "slider")
    {
        pair([&] { keyField(w, "less", tr("desktop.remote.inputs.less")); }, [&] { keyField(w, "more", tr("desktop.remote.inputs.more")); });
        pair([&] { select("padLess", tr("desktop.remote.inputs.padLess"), remote::gamepadButtons(), pads); },
             [&] { select("padMore", tr("desktop.remote.inputs.padMore"), remote::gamepadButtons(), pads); });
        select("axis", tr("desktop.remote.inputs.axis"), remote::gamepadAxes(), "desktop.remote.inputs.axes.");
    }
    else
    {
        std::string keys = get("keys");
        const Option modes[] = {{"", tr("desktop.remote.inputs.keysNone")},
                                {"x", tr("desktop.remote.inputs.keysX")},
                                {"y", tr("desktop.remote.inputs.keysY")},
                                {"xy", tr("desktop.remote.inputs.keysXY")}};
        if (selectField(tr("desktop.remote.inputs.keys").c_str(), keys, modes))
            assign(uid, "keys", keys);
        const std::vector<std::string> slots = remote::keySlots(w, a);
        for (std::size_t i = 0; i + 1 < slots.size(); i += 2)
            pair([&] { keyField(w, slots[i], tr("desktop.remote.inputs." + slots[i])); },
                 [&] { keyField(w, slots[i + 1], tr("desktop.remote.inputs." + slots[i + 1])); });
        static const std::vector<std::string> sticks = {"left", "right"};
        select("stick", tr("desktop.remote.inputs.stick"), sticks, "desktop.remote.inputs.sticks.");
    }
    // A key that also steers another widget.
    const auto users = remote::assignedKeys(*m_layout, m_ui.remoteInputs().of(m_stateKey));
    std::set<std::string> warned;
    for (const std::string& slot : remote::keySlots(w, a))
    {
        const std::string key = get(slot);
        const auto it = users.find(key);
        if (key.empty() || it == users.end() || it->second.size() < 2 || !warned.insert(key).second)
            continue;
        std::string names;
        for (const std::string& other : it->second)
            if (other != uid)
                if (const Widget* o = m_layout->find(other))
                    names += (names.empty() ? "" : ", ") + o->name();
        note(tr("desktop.remote.inputs.taken", {{"key", key}, {"names", names}}), palette().warnText);
    }
    note(tr("desktop.remote.inputs.note"), palette().dimText);
}

void RemoteEditor::drawLayoutProperties()
{
    const remote::Layout layout = *m_layout;
    ImGui::PushFont(fonts().bold, kTextSize);
    ImGui::TextUnformatted(tr("remote.controller").c_str());
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", m_path.c_str());
    ImGui::Spacing();
    int controls = 0;
    int indicators = 0;
    int conflicts = 0;
    for (const Widget& w : layout.widgets)
    {
        (remote::isIndicator(w.kind()) ? indicators : controls) += 1;
        if (hasConflict(w))
            ++conflicts;
    }
    ImGui::TextUnformatted((tr("remote.controlCount", {{"count", controls}}) + " · " + tr("remote.indicatorCount", {{"count", indicators}})).c_str());
    if (conflicts > 0)
        note(tr("remote.conflicts", {{"count", conflicts}}), palette().danger);

    // Offered once the project binds hubs: every file a hub can run, with the hubs running it.
    const project::OpenProject* open = m_ui.bench().find(m_project);
    if (open && (!open->project().hubs.empty() || !layout.files.empty()))
    {
        const project::Project& p = open->project();
        std::vector<std::string> entries;
        for (const project::ProjectFile& f : p.files)
            if (!f.binary && project::foldCase(f.path).ends_with(".py") && !project::isSceneFile(f) && !remote::isRemoteFile(f.path))
                entries.push_back(f.path);
        for (const std::string& f : layout.files)
            if (std::ranges::find(entries, f) == entries.end())
                entries.push_back(f);
        ImGui::Spacing();
        sectionTitle(tr("remote.usedBy"));
        ImGui::BeginDisabled(m_readOnly);
        bool every = layout.files.empty();
        if (checkField(tr("remote.everyHub").c_str(), every) && every)
            setFiles({});
        for (const std::string& entry : entries)
        {
            std::string hubs;
            for (const project::HubBinding& b : p.hubs)
                if (b.entry == entry)
                {
                    const std::string key = device::DeviceManager::keyOfChip(b.chipId);
                    const std::string label = m_ui.devices().find(key) ? m_ui.devices().label(key)
                                              : !b.name.empty()       ? b.name
                                                                      : "…" + b.chipId.substr(b.chipId.size() > 4 ? b.chipId.size() - 4 : 0);
                    hubs += (hubs.empty() ? "" : ", ") + label;
                }
            bool chosen = std::ranges::find(layout.files, entry) != layout.files.end();
            const std::string label = hubs.empty() ? tr("remote.hubsRunningFile", {{"file", entry}}) : tr("remote.hubsRunning", {{"file", entry}, {"hubs", hubs}});
            if (checkField((label + "##" + entry).c_str(), chosen))
            {
                std::vector<std::string> files = layout.files;
                if (chosen)
                    files.push_back(entry);
                else
                    std::erase(files, entry);
                setFiles(std::move(files));
            }
        }
        ImGui::EndDisabled();
    }
    ImGui::Spacing();
    codeUsage(remote::layoutUsage(layout));
    ImGui::Spacing();
    helpText(tr("desktop.remote.help"));
}

} // namespace b2op::ui
