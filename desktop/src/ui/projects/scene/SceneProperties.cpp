// The scene editor's properties (a port of the web app's WidgetProperties.tsx and
// SceneProperties.tsx). With several widgets selected it shows what they all have; a field
// whose values differ says so, and a change goes to all of them.

#include "SceneEditor.h"
#include "SceneKinds.h"

#include "projects/ProjectUi.h"

#include "base/JsValue.h"
#include "base/Files.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Workbench.h"
#include "scene/Geometry.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Textures.h"
#include "ui/Widgets.h"

#include <fmt/format.h>

#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <set>
#include <sstream>

namespace b2op::ui
{

using base::Json;
using i18n::tr;
using scene::SceneDoc;
using scene::SceneWidget;

namespace
{

constexpr std::array<std::string_view, 5> kTextKinds = {"label", "button", "checkbox", "textarea", "qrcode"};
constexpr std::array<std::string_view, 3> kItemKinds = {"list", "roller", "dropdown"};
constexpr std::array<std::string_view, 3> kCheckKinds = {"checkbox", "switch", "led"};
constexpr std::array<int, 3> kFontSizes = {14, 16, 24};

struct ArcPreset
{
    const char* id;
    int start;
    int end;
};
constexpr std::array<ArcPreset, 10> kArcPresets = {{{"full", 0, 360},
                                                    {"gauge", 135, 45},
                                                    {"top", 180, 0},
                                                    {"bottom", 0, 180},
                                                    {"left", 90, 270},
                                                    {"right", 270, 90},
                                                    {"tr", 270, 0},
                                                    {"tl", 180, 270},
                                                    {"br", 0, 90},
                                                    {"bl", 90, 180}}};

template <std::size_t N>
bool in(const std::array<std::string_view, N>& kinds, std::string_view kind)
{
    return std::ranges::find(kinds, kind) != kinds.end();
}

std::string lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Json number(double v)
{
    return base::jsonNumber(v);
}

std::optional<ImU32> colourOf(const Json& v)
{
    const std::string hex = scene::hexColor(v, "");
    if (hex.empty())
        return std::nullopt;
    const unsigned long c = std::stoul(hex.substr(2), nullptr, 16);
    return IM_COL32((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 0xFF);
}

std::string hexOf(ImU32 c)
{
    char text[8];
    std::snprintf(text, sizeof text, "#%02x%02x%02x", static_cast<unsigned>(c & 0xFF), static_cast<unsigned>((c >> 8) & 0xFF),
                  static_cast<unsigned>((c >> 16) & 0xFF));
    return text;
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
    // Both labels on one line, whatever the first field's baseline.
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

} // namespace

void SceneEditor::drawProperties()
{
    if (!m_doc)
        return;
    // A copy: a change below replaces the scene, the rows point into this one.
    const SceneDoc doc = *m_doc;
    std::vector<const SceneWidget*> sel;
    for (const SceneWidget& w : doc.widgets)
        if (m_selection.contains(w.uid()))
            sel.push_back(&w);
    if (sel.empty())
    {
        drawSceneProperties();
        return;
    }
    if (std::ranges::any_of(sel, [](const SceneWidget* w) { return !scene::isKnownKind(w->kind()); }))
    {
        helpText(tr("desktop.scene.cannotEdit"));
        if (!m_readOnly && button(tr("common.delete"), {.kind = ButtonKind::Danger}))
            deleteSelected();
        return;
    }
    ImGui::BeginDisabled(m_readOnly);
    const SceneWidget& w = *sel.front();
    const std::string k = w.kind();
    const bool single = sel.size() == 1;
    const auto all = [&](const std::function<bool(const SceneWidget&)>& test) {
        return std::ranges::all_of(sel, [&](const SceneWidget* s) { return test(*s); });
    };
    const auto allKinds = [&](std::initializer_list<std::string_view> kinds) {
        return all([&](const SceneWidget& s) { return std::ranges::find(kinds, s.kind()) != kinds.end(); });
    };
    const auto sameKind = all([&](const SceneWidget& s) { return s.kind() == k; });
    /// A label, with a note when the selected widgets differ in it.
    const auto label = [&](const std::string& text, const std::function<Json(const SceneWidget&)>& get) {
        const Json v = get(w);
        const bool mixed = std::ranges::any_of(sel, [&](const SceneWidget* s) { return get(*s) != v; });
        return mixed ? text + " " + tr("desktop.scene.mixed") : text;
    };
    // Fields: the first widget's value, a change for every selected one.
    const auto num = [&](const std::string& text, const std::function<double(const SceneWidget&)>& get,
                         const std::function<Json(const SceneWidget&, double)>& patch, double min = -1e6, double max = 1e6) {
        double v = get(w);
        const std::string shown = label(text, [&](const SceneWidget& s) { return Json(get(s)); });
        if (numberField((shown + "##" + text).c_str(), v, {.min = min, .max = max}))
            updateSelected([&](const SceneWidget& s) { return patch(s, v); }, "prop:" + text);
    };
    const auto check = [&](const std::string& text, const std::function<bool(const SceneWidget&)>& get, const std::function<Json(bool)>& patch) {
        bool v = get(w);
        const std::string shown = label(text, [&](const SceneWidget& s) { return Json(get(s)); });
        if (checkField((shown + "##" + text).c_str(), v))
            updateSelected([&](const SceneWidget&) { return patch(v); }, "prop:" + text);
    };
    const auto select = [&](const std::string& text, std::span<const Option> options, const std::function<std::string(const SceneWidget&)>& get,
                            const std::function<Json(const std::string&)>& patch) {
        std::string v = get(w);
        const std::string shown = label(text, [&](const SceneWidget& s) { return Json(get(s)); });
        if (selectField((shown + "##" + text).c_str(), v, options))
            updateSelected([&](const SceneWidget&) { return patch(v); }, "prop:" + text);
    };
    const auto colour = [&](const std::string& text, const char* key, bool required = false) {
        std::optional<ImU32> v = colourOf(w.at(key));
        const std::string shown = label(text, [&](const SceneWidget& s) { return s.at(key); });
        if (colourField((shown + "##" + key).c_str(), v, required))
            updateSelected([&](const SceneWidget&) { return Json{{key, v ? Json(hexOf(*v)) : Json()}}; }, std::string("prop:") + key);
    };
    const auto textValue = [&](const std::string& text, const char* key, bool area) {
        std::string v = w.text(key);
        const std::string shown = label(text, [&](const SceneWidget& s) { return Json(s.text(key)); });
        if (area ? textAreaField((shown + "##" + key).c_str(), v) : textField((shown + "##" + key).c_str(), v))
            updateSelected([&](const SceneWidget&) { return Json{{key, v}}; }, std::string("prop:") + key);
    };
    const auto group = [&](const char* id, const std::string& title, bool openByDefault = true) {
        ImGui::PushID(id);
        const bool open = ImGui::CollapsingHeader((title + "###" + id).c_str(), openByDefault ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        ImGui::PopID();
        return open;
    };

    // Title: the kind, or how many.
    ImGui::PushFont(fonts().bold, kTextSize);
    ImGui::TextUnformatted(single ? kindLabel(k).c_str() : tr("desktop.scene.selected", {{"count", static_cast<int>(sel.size())}}).c_str());
    ImGui::PopFont();
    ImGui::Spacing();

    const std::string colourLabel = !sameKind                      ? tr("props.textColour")
                                    : (k == "line" || k == "arcline") ? tr("props.lineColour")
                                    : k == "led"                      ? tr("props.ledColour")
                                    : k == "qrcode"                   ? tr("props.darkColour")
                                    : (k == "bar" || k == "slider" || k == "arc" || k == "spinner" || k == "chart") ? tr("props.indicatorColour")
                                    : k == "roller"                                                                    ? tr("props.selectionColour")
                                    : k == "switch"                                                                    ? tr("props.onColour")
                                    : k == "tabview"                                                                   ? tr("props.activeTabColour")
                                                                                                                       : tr("props.textColour");
    const std::string bgLabel = !sameKind                          ? tr("sceneEditor.background")
                                : k == "qrcode"                    ? tr("props.lightColour")
                                : (k == "arc" || k == "spinner")   ? tr("props.trackColour")
                                : (k == "rect" || k == "ellipse")  ? tr("props.fill")
                                                                   : tr("sceneEditor.background");

    // ── General ──
    if (group("general", tr("props.general")))
    {
        if (single)
        {
            std::string name = w.name();
            if (textField(tr("props.name").c_str(), name,
                          {.validate = [&](const std::string& v) { return scene::nameProblem(base::trim(v), doc, w.uid(), k); }}))
                renameWidget(w.uid(), std::string(base::trim(name)));
        }
        // The container: never one of the selection or inside it.
        std::set<std::string> own;
        for (const SceneWidget* s : sel)
            own.merge(scene::subtree(doc, s->uid()));
        std::vector<std::string> values{""};
        std::vector<std::string> labels{tr("props.screen")};
        for (const SceneWidget& c : doc.widgets)
            if (scene::isContainer(c.kind()) && !own.contains(c.uid()))
            {
                values.push_back(c.uid());
                labels.push_back(c.name() + " (" + kindLabel(c.kind()) + ")");
            }
        std::vector<Option> options;
        for (std::size_t i = 0; i < values.size(); ++i)
            options.push_back({values[i], labels[i]});
        select(tr("props.inside"), options, [](const SceneWidget& s) { return s.parent().value_or(""); }, [&](const std::string& v) {
            const SceneWidget* c = v.empty() ? nullptr : doc.find(v);
            return Json{{"parent", v.empty() ? Json() : Json(v)}, {"tab", c && c->kind() == "tabview" ? Json(0) : Json()}, {"x", 0}, {"y", 0}};
        });
        const SceneWidget* parent = w.parent() ? doc.find(*w.parent()) : nullptr;
        if (parent && parent->kind() == "tabview" && all([&](const SceneWidget& s) { return s.parent() == w.parent(); }))
        {
            std::vector<std::string> tabs = parent->strings("items");
            if (tabs.empty())
                tabs = {tr("scene.defaults.tab")};
            std::vector<std::string> ids;
            for (std::size_t i = 0; i < tabs.size(); ++i)
                ids.push_back(std::to_string(i));
            std::vector<Option> tabOptions;
            for (std::size_t i = 0; i < tabs.size(); ++i)
                tabOptions.push_back({ids[i], tabs[i]});
            select(tr("props.tab"), tabOptions, [](const SceneWidget& s) { return std::to_string(static_cast<int>(s.numberOr("tab", 0))); },
                   [](const std::string& v) { return Json{{"tab", std::stoi(v)}}; });
        }
        check(tr("props.hidden"), [](const SceneWidget& s) { return s.truthy("hidden"); },
              [](bool v) { return Json{{"hidden", v ? Json(true) : Json()}}; });
    }

    // ── Layout ──
    if (group("layout", tr("props.layout")))
    {
        pair([&] { num("X", [](const SceneWidget& s) { return s.x(); }, [](const SceneWidget&, double v) { return Json{{"x", number(v)}}; }); },
             [&] { num("Y", [](const SceneWidget& s) { return s.y(); }, [](const SceneWidget&, double v) { return Json{{"y", number(v)}}; }); });
        if (allKinds({"qrcode"}))
            num(tr("props.maxSize", {{"size", static_cast<int>(scene::drawnSize(w).x)}}), [](const SceneWidget& s) { return std::min(s.w(), s.h()); },
                [](const SceneWidget&, double v) { return Json{{"w", number(v)}, {"h", number(v)}}; }, 8);
        else if (all([](const SceneWidget& s) { return s.kind() != "line"; }))
        {
            const auto aspect = [](const SceneWidget& s) { return s.kind() == "image" && s.at("keepAspect") != false && s.w() > 0 && s.h() > 0; };
            pair([&] {
                num(tr("props.width"), [](const SceneWidget& s) { return s.w(); },
                    [&](const SceneWidget& s, double v) {
                        return aspect(s) ? Json{{"w", number(v)}, {"h", number(std::max(1.0, std::round(v * s.h() / s.w())))}} : Json{{"w", number(v)}};
                    },
                    1);
            },
                 [&] {
                     num(tr("props.height"), [](const SceneWidget& s) { return s.h(); },
                         [&](const SceneWidget& s, double v) {
                             return aspect(s) ? Json{{"h", number(v)}, {"w", number(std::max(1.0, std::round(v * s.w() / s.h())))}} : Json{{"h", number(v)}};
                         },
                         1);
                 });
        }
        if (all([](const SceneWidget& s) { return s.kind() != "line"; }))
            num(tr("props.rotation"), [](const SceneWidget& s) { return scene::widgetAngle(s); },
                [](const SceneWidget&, double v) {
                    const double a = scene::normAngle(v);
                    return Json{{"angle", a != 0 ? number(a) : Json()}};
                },
                -360, 360);
        if (single && scene::isOutside(doc, w))
        {
            const SceneWidget* parent = w.parent() ? doc.find(*w.parent()) : nullptr;
            ImGui::PushStyleColor(ImGuiCol_Text, palette().danger);
            ImGui::TextWrapped("%s", (parent ? tr("props.outsideParent", {{"parent", parent->name()}}) : tr("props.outsideScreen")).c_str());
            ImGui::PopStyleColor();
            if (button(tr("props.moveIntoView"), {.small = true}))
            {
                const scene::Vec c = scene::clampedPos(doc, w);
                commit(scene::updateWidget(doc, w.uid(), {{"x", number(c.x)}, {"y", number(c.y)}}));
            }
        }
    }

    // ── Content ──
    const bool hasContent = all([](const SceneWidget& s) { return in(kTextKinds, s.kind()); }) ||
                            (single && (in(kItemKinds, k) || k == "tabview" || k == "image" || k == "chart" || k == "table"));
    if (hasContent && group("content", k == "image" && single ? tr("files.kinds.image") : tr("props.content")))
    {
        if (all([](const SceneWidget& s) { return in(kTextKinds, s.kind()); }))
            textValue(k == "qrcode" && sameKind ? tr("props.qrData") : tr("props.text"), "text", allKinds({"label", "textarea"}));
        if (allKinds({"label"}))
        {
            std::vector<Option> modes;
            for (const std::string_view m : scene::kLongModes)
                modes.push_back({m, tr("props.longModes." + std::string(m))});
            select(tr("props.longText"), modes, [](const SceneWidget& s) { return s.has("longMode") ? s.text("longMode") : std::string("wrap"); },
                   [](const std::string& v) { return Json{{"longMode", v == "wrap" ? Json() : Json(v)}}; });
        }
        if (single && (in(kItemKinds, k) || k == "tabview"))
        {
            // The items, each with an icon for a menu list.
            sectionTitle(k == "tabview" ? tr("props.tabs") : tr("props.items"));
            std::vector<std::string> items = w.strings("items");
            std::vector<std::string> itemIcons = w.strings("icons");
            itemIcons.resize(items.size());
            bool changed = false;
            int removed = -1;
            for (std::size_t i = 0; i < items.size(); ++i)
            {
                ImGui::PushID(static_cast<int>(i));
                if (k == "list")
                {
                    std::string icon = itemIcons[i];
                    std::vector<Option> symbols;
                    std::vector<std::string> names;
                    for (const std::string& s : scene::symbolNames())
                        names.push_back(s.empty() ? std::string("—") : lower(s));
                    for (std::size_t n = 0; n < names.size(); ++n)
                        symbols.push_back({scene::symbolNames()[n], names[n]});
                    ImGui::SetNextItemWidth(px(80));
                    if (selectField("##icon", icon, symbols))
                    {
                        itemIcons[i] = icon;
                        changed = true;
                    }
                    if (ImGui::IsItemHovered())
                        tooltip(tr("sceneEditor.icon"));
                    ImGui::SameLine();
                }
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - iconButtonWidth() - ImGui::GetStyle().ItemSpacing.x);
                if (textField("##item", items[i]))
                    changed = true;
                ImGui::SameLine();
                if (iconButton("remove", icons::kX, tr("sceneEditor.remove")))
                    removed = static_cast<int>(i);
                ImGui::PopID();
            }
            if (removed >= 0)
            {
                items.erase(items.begin() + removed);
                itemIcons.erase(itemIcons.begin() + removed);
                changed = true;
            }
            if (button("+ " + tr("sceneEditor.add"), {.small = true}))
            {
                items.push_back(tr("scene.defaults.itemN", {{"n", static_cast<int>(items.size()) + 1}}));
                itemIcons.emplace_back();
                changed = true;
            }
            if (changed)
            {
                Json patch{{"items", items}, {"value", number(std::min(w.numberOr("value", 0), std::max(0.0, static_cast<double>(items.size()) - 1)))}};
                if (k == "list")
                    patch["icons"] = itemIcons;
                commit(scene::updateWidget(doc, w.uid(), patch));
            }
        }
        if (single && (k == "roller" || k == "dropdown" || k == "tabview"))
        {
            std::vector<std::string> items = w.strings("items");
            if (items.empty())
                items = {tr("scene.defaults.tab")};
            std::vector<std::string> ids;
            for (std::size_t i = 0; i < items.size(); ++i)
                ids.push_back(std::to_string(i));
            std::vector<Option> options;
            for (std::size_t i = 0; i < items.size(); ++i)
                options.push_back({ids[i], items[i]});
            select(k == "tabview" ? tr("props.activeTab") : tr("props.selected"), options,
                   [](const SceneWidget& s) { return std::to_string(static_cast<int>(s.numberOr("value", 0))); },
                   [](const std::string& v) { return Json{{"value", std::stoi(v)}}; });
        }
        if (allKinds({"tabview"}))
            num(tr("props.tabBarHeight"), [](const SceneWidget& s) { return s.numberOr("barSize", 20); },
                [](const SceneWidget&, double v) { return Json{{"barSize", number(v)}}; }, 8);
        if (single && k == "image")
            drawImageField(w);
        if (single && k == "chart")
        {
            std::vector<Option> types{{"line", tr("props.chartLine")}, {"bar", tr("props.bars")}};
            pair([&] {
                select(tr("props.chartType"), types, [](const SceneWidget& s) { return s.has("chartType") ? s.text("chartType") : std::string("line"); },
                       [](const std::string& v) { return Json{{"chartType", v}}; });
            },
                 [&] {
                     num(w.at("chartType") == "bar" ? tr("props.bars") : tr("props.pointsCount"), [](const SceneWidget& s) { return scene::chartPointCount(s); },
                         [](const SceneWidget&, double v) { return Json{{"pointCount", number(v)}}; }, 2, 1000);
                 });
            std::string values;
            for (const Json& v : w.at("values").is_array() ? w.at("values") : Json::array())
                values += (values.empty() ? "" : ", ") + base::jsString(v);
            if (textField(tr("props.startValues").c_str(), values))
            {
                Json list = Json::array();
                std::string token;
                std::istringstream in(values);
                while (in >> token)
                    for (const std::string_view part : base::split(token, ','))
                        if (const auto n = base::jsStringToNumber(base::trim(part)); n && !base::trim(part).empty())
                            list.push_back(number(scene::jsRound(*n)));
                commit(scene::updateWidget(doc, w.uid(), {{"values", list}}));
            }
        }
        if (single && k == "table")
        {
            std::string cells;
            for (const Json& row : w.at("cells").is_array() ? w.at("cells") : Json::array())
            {
                std::string line;
                if (row.is_array())
                    for (const Json& c : row)
                        line += (line.empty() ? "" : " | ") + base::jsString(c);
                cells += (cells.empty() ? "" : "\n") + line;
            }
            if (textAreaField(tr("props.cells").c_str(), cells))
            {
                Json rows = Json::array();
                for (const std::string_view line : base::splitLines(cells))
                {
                    if (base::trim(line).empty())
                        continue;
                    Json row = Json::array();
                    for (const std::string_view c : base::split(line, '|'))
                        row.push_back(std::string(base::trim(c)));
                    rows.push_back(std::move(row));
                }
                commit(scene::updateWidget(doc, w.uid(), {{"cells", rows}}));
            }
        }
    }

    // ── Value ──
    const bool ranged = all([](const SceneWidget& s) { return s.kind() == "bar" || s.kind() == "slider" || s.kind() == "arc" || s.kind() == "scale" || s.kind() == "chart"; });
    const bool checks = all([](const SceneWidget& s) { return in(kCheckKinds, s.kind()); });
    if ((ranged || checks || allKinds({"bar", "slider"}) || allKinds({"arc"}) || allKinds({"scale"})) && group("value", tr("props.value")))
    {
        if (ranged)
        {
            const bool valued = allKinds({"bar", "slider", "arc"});
            const float third = std::floor((ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / (valued ? 3.0f : 2.0f));
            const float rowY = ImGui::GetCursorPosY();
            ImGui::BeginGroup();
            ImGui::SetNextItemWidth(third);
            num(tr("props.min"), [](const SceneWidget& s) { return s.numberOr("min", 0); }, [](const SceneWidget&, double v) { return Json{{"min", number(v)}}; });
            ImGui::EndGroup();
            ImGui::SameLine();
            ImGui::SetCursorPosY(rowY);
            ImGui::BeginGroup();
            ImGui::SetNextItemWidth(third);
            num(tr("props.max"), [](const SceneWidget& s) { return s.numberOr("max", 100); }, [](const SceneWidget&, double v) { return Json{{"max", number(v)}}; });
            ImGui::EndGroup();
            if (valued)
            {
                ImGui::SameLine();
                ImGui::SetCursorPosY(rowY);
                ImGui::BeginGroup();
                ImGui::SetNextItemWidth(third);
                num(tr("props.value"), [](const SceneWidget& s) { return s.numberOr("value", 0); },
                    [](const SceneWidget&, double v) { return Json{{"value", number(v)}}; });
                ImGui::EndGroup();
            }
        }
        if (allKinds({"bar", "slider"}))
        {
            std::vector<Option> modes{{"normal", tr("props.fromMin")}, {"symmetrical", tr("props.fromZero")}};
            select(tr("props.fill"), modes, [](const SceneWidget& s) { return s.at("barMode") == "symmetrical" ? std::string("symmetrical") : std::string("normal"); },
                   [](const std::string& v) { return Json{{"barMode", v == "normal" ? Json() : Json("symmetrical")}}; });
        }
        if (allKinds({"arc"}))
        {
            std::vector<Option> modes;
            for (const std::string_view m : scene::kArcModes)
                modes.push_back({m, tr("props.arcModes." + std::string(m))});
            select(tr("props.fill"), modes, [](const SceneWidget& s) { return s.has("arcMode") ? s.text("arcMode") : std::string("normal"); },
                   [](const std::string& v) { return Json{{"arcMode", v == "normal" ? Json() : Json(v)}}; });
        }
        if (checks)
            check(allKinds({"led"}) ? tr("common.on") : tr("props.checked"),
                  [](const SceneWidget& s) { return s.kind() == "led" ? s.at("checked") != false : s.truthy("checked"); },
                  [](bool v) { return Json{{"checked", v}}; });
        if (allKinds({"scale"}))
            pair([&] { num(tr("props.ticks"), [](const SceneWidget& s) { return s.numberOr("ticks", 11); }, [](const SceneWidget&, double v) { return Json{{"ticks", number(v)}}; }, 2); },
                 [&] {
                     num(tr("props.numberEvery"), [](const SceneWidget& s) { return s.numberOr("majorEvery", 5); },
                         [](const SceneWidget&, double v) { return Json{{"majorEvery", number(v)}}; }, 1);
                 });
    }

    // ── Arc ──
    if (allKinds({"arc", "arcline"}) && sameKind && group("arc", tr("scene.kinds.arc")))
    {
        const auto startOf = [](const SceneWidget& s) { return s.numberOr("startAngle", s.kind() == "arc" ? 135 : 180); };
        const auto endOf = [](const SceneWidget& s) { return s.numberOr("endAngle", s.kind() == "arc" ? 45 : 0); };
        const double start = startOf(w);
        const double end = endOf(w);
        const double rot = w.numberOr("rotation", 0);
        std::string preset = "custom";
        if (rot == 0)
            for (const ArcPreset& q : kArcPresets)
                if (q.start == start && q.end == end)
                    preset = q.id;
        std::vector<std::string> presetNames;
        for (const ArcPreset& q : kArcPresets)
            presetNames.push_back(tr(std::string("scene.arcPresets.") + q.id));
        std::vector<Option> presets;
        for (std::size_t i = 0; i < kArcPresets.size(); ++i)
            presets.push_back({kArcPresets[i].id, presetNames[i]});
        presets.push_back({"custom", tr("props.customShape")});
        if (selectField(tr("props.shape").c_str(), preset, presets))
            for (const ArcPreset& q : kArcPresets)
                if (preset == q.id)
                    updateSelected([&](const SceneWidget&) { return Json{{"startAngle", q.start}, {"endAngle", q.end}, {"rotation", Json()}}; }, "arc:preset");
        drawAngleDial(w);
        pair([&] {
            num(tr("props.start"), startOf, [](const SceneWidget&, double v) { return Json{{"startAngle", number(v)}}; }, 0, 360);
        },
             [&] {
                 num(tr("props.length"), [&](const SceneWidget& s) { return scene::sweepOf(startOf(s), endOf(s)); },
                     [&](const SceneWidget& s, double len) {
                         const double st = startOf(s);
                         const double r = s.numberOr("rotation", 0);
                         // A full circle must be 0 → 360 in LVGL: the start goes into the rotation.
                         if (len >= 360)
                         {
                             const double turned = std::fmod(r + st, 360);
                             return Json{{"startAngle", 0}, {"endAngle", 360}, {"rotation", turned != 0 ? number(turned) : Json()}};
                         }
                         return Json{{"endAngle", number(std::fmod(st + std::max(1.0, len), 360))}};
                     },
                     1, 360);
             });
        pair([&] { num(tr("props.end"), endOf, [](const SceneWidget&, double v) { return Json{{"endAngle", number(v)}}; }, 0, 360); },
             [&] {
                 num(tr("props.arcRotation"), [](const SceneWidget& s) { return s.numberOr("rotation", 0); },
                     [](const SceneWidget&, double v) { return Json{{"rotation", v != 0 ? number(v) : Json()}}; }, 0, 359);
             });
        num(k == "arc" ? tr("props.arcWidth") : tr("props.lineWidth"), [](const SceneWidget& s) { return s.numberOr("width", s.kind() == "arc" ? scene::kLvArcWidth : 3); },
            [](const SceneWidget&, double v) { return Json{{"width", number(v)}}; }, 1);
        helpText(tr("props.dialHint"));
        if (k == "arc")
        {
            check(tr("props.stretch"), [](const SceneWidget& s) { return s.truthy("stretch"); }, [](bool v) { return Json{{"stretch", v ? Json(true) : Json()}}; });
            if (single && !w.truthy("stretch") && w.w() != w.h())
                helpText(tr("props.notStretched"));
        }
        check(tr("props.roundEnds"), [](const SceneWidget& s) { return s.at("rounded") != false; }, [](bool v) { return Json{{"rounded", v ? Json() : Json(false)}}; });
        if (single)
        {
            bool cropped = w.has("crop") && !w.at("crop").is_null();
            if (checkField(tr("props.crop").c_str(), cropped))
                commit(scene::updateWidget(doc, w.uid(), {{"crop", cropped ? Json{{"x", 0}, {"y", 0}, {"w", number(w.w())}, {"h", number(std::max(1.0, std::round(w.h() / 2)))}} : Json()}}));
            if (cropped)
            {
                const scene::Box c = scene::effectiveCrop(w).value_or(scene::Box{0, 0, w.w(), w.h()});
                const auto setCrop = [&](const char* key, double v) {
                    Json crop{{"x", number(c.x)}, {"y", number(c.y)}, {"w", number(c.w)}, {"h", number(c.h)}};
                    crop[key] = number(v);
                    commit(scene::updateWidget(doc, w.uid(), {{"crop", crop}}), std::string("crop:") + key);
                };
                const auto cropNum = [&](const std::string& text, const char* key, double value, double min, double max) {
                    double v = value;
                    if (numberField(text.c_str(), v, {.min = min, .max = max}))
                        setCrop(key, v);
                };
                pair([&] { cropNum(tr("props.cropX"), "x", c.x, 0, w.w() - 1); }, [&] { cropNum(tr("props.cropY"), "y", c.y, 0, w.h() - 1); });
                pair([&] { cropNum(tr("props.cropWidth"), "w", c.w, 1, w.w()); }, [&] { cropNum(tr("props.cropHeight"), "h", c.h, 1, w.h()); });
                helpText(tr("props.cropHint"));
            }
        }
    }

    // ── Spinner ──
    if (allKinds({"spinner"}) && group("spinner", tr("scene.kinds.spinner")))
    {
        pair([&] {
            num(tr("props.turnTime"), [](const SceneWidget& s) { return s.numberOr("spinTime", 1000); }, [](const SceneWidget&, double v) { return Json{{"spinTime", number(v)}}; },
                100);
        },
             [&] {
                 num(tr("props.arcLength"), [](const SceneWidget& s) { return s.numberOr("spinArc", 200); },
                     [](const SceneWidget&, double v) { return Json{{"spinArc", number(v)}}; }, 1, 359);
             });
        num(tr("props.arcWidth"), [](const SceneWidget& s) { return s.numberOr("width", scene::kLvArcWidth); },
            [](const SceneWidget&, double v) { return Json{{"width", number(v)}}; }, 1);
    }

    // ── Line ──
    if (allKinds({"line"}) && group("line", tr("scene.kinds.line")))
    {
        num(tr("props.lineWidth"), [](const SceneWidget& s) { return s.numberOr("width", 2); }, [](const SceneWidget&, double v) { return Json{{"width", number(v)}}; }, 1);
        if (single && scene::points(w).size() >= 3)
        {
            if (button(w.truthy("closed") ? tr("props.openLoop") : tr("props.closeLoop"), {.small = true}))
                commit(scene::updateWidget(doc, w.uid(), {{"closed", w.truthy("closed") ? Json() : Json(true)}}));
        }
        if (all([](const SceneWidget& s) { return s.truthy("closed"); }))
        {
            check(tr("props.fill"), [](const SceneWidget& s) { return s.truthy("bg"); },
                  [&](bool v) { return Json{{"bg", v ? (w.truthy("bg") ? w.at("bg") : Json("#2196f3")) : Json()}}; });
            if (w.truthy("bg"))
                colour(tr("props.fillColour"), "bg", true);
        }
        else
            helpText(tr("props.closeToFill"));
        check(tr("props.roundEnds"), [](const SceneWidget& s) { return s.at("rounded") != false; }, [](bool v) { return Json{{"rounded", v ? Json() : Json(false)}}; });
        pair([&] {
            num(tr("props.dash"), [](const SceneWidget& s) { return s.numberOr("dashWidth", 0); },
                [](const SceneWidget&, double v) { return Json{{"dashWidth", v != 0 ? number(v) : Json()}}; }, 0);
        },
             [&] {
                 num(tr("props.gap"), [](const SceneWidget& s) { return s.numberOr("dashGap", 0); },
                     [](const SceneWidget&, double v) { return Json{{"dashGap", v != 0 ? number(v) : Json()}}; }, 0);
             });
        helpText(tr("props.dashHint"));
    }

    // ── Appearance ──
    if (group("appearance", tr("props.appearance")))
    {
        if (all([](const SceneWidget& s) { return s.kind() != "image"; }))
            colour(colourLabel, "color");
        if (allKinds({"rect", "ellipse"}))
            check(tr("props.fill"), [](const SceneWidget& s) { return s.truthy("bg"); },
                  [&](bool v) { return Json{{"bg", v ? (w.truthy("bg") ? w.at("bg") : Json("#2196f3")) : Json()}}; });
        if (all([](const SceneWidget& s) {
                const std::string sk = s.kind();
                return sk != "line" && sk != "led" && sk != "switch" && sk != "checkbox" && sk != "arcline" && !((sk == "rect" || sk == "ellipse") && !s.truthy("bg"));
            }))
            colour(bgLabel, "bg");
        const bool boxed = all([](const SceneWidget& s) {
            const std::string sk = s.kind();
            return sk != "line" && sk != "led" && sk != "spinner" && sk != "qrcode" && sk != "arc" && sk != "arcline" && sk != "scale" && sk != "switch" && sk != "checkbox";
        });
        if (boxed)
        {
            const bool round = all([](const SceneWidget& s) { return s.kind() != "ellipse"; });
            const auto border = [&] {
                num(tr("props.border"), [](const SceneWidget& s) { return s.numberOr("border", 0); }, [](const SceneWidget&, double v) { return Json{{"border", number(v)}}; }, 0);
            };
            if (round)
                pair(border, [&] {
                    num(tr("props.radius"), [](const SceneWidget& s) { return s.numberOr("radius", 0); }, [](const SceneWidget&, double v) { return Json{{"radius", number(v)}}; }, 0);
                });
            else
                border();
            if (w.numberOr("border", 0) > 0)
                colour(tr("props.borderColour"), "borderColor");
        }
        num(tr("props.opacity"), [](const SceneWidget& s) { return s.numberOr("opacity", 100); },
            [](const SceneWidget&, double v) { return Json{{"opacity", v >= 100 ? Json() : number(v)}}; }, 0, 100);
    }

    // ── Text ──
    const bool textish = all([](const SceneWidget& s) {
        static const std::set<std::string> kinds = {"label", "button", "checkbox", "textarea", "list", "roller", "dropdown", "table", "tabview", "panel", "scrollbox", "scale", "arc"};
        return kinds.contains(s.kind());
    });
    if (textish && group("text", tr("props.textStyle")))
    {
        std::vector<std::string> sizes;
        for (const int s : kFontSizes)
            sizes.push_back(std::to_string(s));
        std::vector<Option> fontOptions;
        for (const std::string& s : sizes)
            fontOptions.push_back({s, s});
        const bool aligned = all([](const SceneWidget& s) { return s.kind() == "label" || s.kind() == "textarea" || s.kind() == "table"; });
        const auto font = [&] {
            select(tr("settings.code.fontSize"), fontOptions,
                   [](const SceneWidget& s) { return s.at("font").is_number() ? base::jsString(s.at("font")) : std::string("14"); },
                   [](const std::string& v) { return Json{{"font", v == "14" ? Json() : Json(std::stoi(v))}}; });
        };
        if (aligned)
        {
            std::vector<Option> aligns{{"left", tr("common.left")}, {"center", tr("props.center")}, {"right", tr("common.right")}};
            pair(font, [&] {
                select(tr("props.align"), aligns, [](const SceneWidget& s) { return s.has("align") ? s.text("align") : std::string("left"); },
                       [](const std::string& v) { return Json{{"align", v == "left" ? Json() : Json(v)}}; });
            });
        }
        else
            font();
        pair([&] {
            num(tr("props.letterSpacing"), [](const SceneWidget& s) { return s.numberOr("letterSpace", 0); },
                [](const SceneWidget&, double v) { return Json{{"letterSpace", v != 0 ? number(v) : Json()}}; });
        },
             [&] {
                 num(tr("props.lineSpacing"), [](const SceneWidget& s) { return s.numberOr("lineSpace", 0); },
                     [](const SceneWidget&, double v) { return Json{{"lineSpace", v != 0 ? number(v) : Json()}}; });
             });
    }

    // ── Points ──
    if (single && k == "line" && group("points", tr("props.pointsGroup", {{"count", static_cast<int>(scene::points(w).size())}}), false))
    {
        helpText(tr("props.pointsHint"));
        std::string text;
        for (const scene::Point& p : scene::points(w))
            text += (text.empty() ? "" : "\n") + base::jsNumberToString(p[0]) + ", " + base::jsNumberToString(p[1]);
        if (textAreaField(tr("props.pointsText").c_str(), text, 5))
        {
            std::vector<scene::Point> points;
            for (const std::string_view line : base::splitLines(text))
            {
                std::vector<double> numbers;
                std::string token;
                for (const char ch : line)
                {
                    if (ch == ',' || ch == ' ' || ch == '\t')
                    {
                        if (!token.empty())
                            if (const auto n = base::jsStringToNumber(token))
                                numbers.push_back(*n);
                        token.clear();
                    }
                    else
                        token += ch;
                }
                if (!token.empty())
                    if (const auto n = base::jsStringToNumber(token))
                        numbers.push_back(*n);
                if (numbers.size() >= 2)
                    points.push_back({scene::jsRound(numbers[0]), scene::jsRound(numbers[1])});
            }
            if (points.size() >= 2)
            {
                SceneWidget n = w;
                scene::setPoints(n, points);
                n = scene::normalizeLine(n);
                commit(scene::updateWidget(doc, w.uid(), {{"x", n.at("x")}, {"y", n.at("y")}, {"points", n.at("points")}}));
            }
        }
    }

    ImGui::Spacing();
    if (single)
        codeUsage(scene::usageFor(w, m_module));
    ImGui::Spacing();
    const bool withContents = std::ranges::any_of(sel, [&](const SceneWidget* s) {
        return scene::isContainer(s->kind()) && std::ranges::any_of(doc.widgets, [&](const SceneWidget& o) { return o.parent() == s->uid(); });
    });
    if (button(withContents ? tr("props.deleteWithContents") : tr("common.delete"), {.kind = ButtonKind::Danger}))
        deleteSelected();
    ImGui::EndDisabled();
}

void SceneEditor::drawImageField(const SceneWidget& w)
{
    // Upload (kept as the original, a PNG that fits the screen in the project), a project
    // image, or a path; files dropped here go to this widget (src/ui/scene/ImageField.tsx).
    const project::OpenProject* open = m_ui.bench().find(m_project);
    if (!open)
        return;
    const std::string uid = w.uid();
    if (button(tr("sceneEditor.uploadImage"), {.icon = icons::kUpload, .small = true, .tooltip = tr("sceneEditor.uploadImageTitle").c_str()}))
        m_ui.pickImage([alive = m_alive, this, uid](const std::filesystem::path& file, std::string bytes) {
            if (*alive)
                uploadImage(base::pathToUtf8(file.filename()), std::move(bytes), std::nullopt, uid);
        });
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows) && !m_readOnly)
        m_ui.claimImageDrop([alive = m_alive, this, uid](const std::vector<std::filesystem::path>& paths) {
            if (!*alive || paths.empty())
                return;
            if (base::Result<std::string> bytes = base::readFile(paths.front()))
                uploadImage(base::pathToUtf8(paths.front().filename()), std::move(*bytes), std::nullopt, uid);
        });
    const std::optional<std::string> target = scene::resolveSceneSrc(m_path, w.text("src"));
    const project::ProjectFile* file = target ? open->project().file(*target) : nullptr;
    if (file)
    {
        ImGui::SameLine();
        if (button(tr("common.open"), {.icon = icons::kExternalLink, .small = true}))
            m_ui.openFile(m_project, file->path);
    }
    std::vector<std::string> paths{""};
    std::vector<std::string> names{file ? std::string("—") : tr("sceneEditor.choose")};
    for (const project::ProjectFile& f : open->project().files)
        if (f.binary && project::binaryTypeOf(f.path).starts_with("image/"))
        {
            paths.push_back(f.path);
            names.push_back(f.path);
        }
    if (paths.size() > 1)
    {
        std::vector<Option> options;
        for (std::size_t i = 0; i < paths.size(); ++i)
            options.push_back({paths[i], names[i]});
        std::string current = file ? file->path : std::string();
        if (selectField(tr("sceneEditor.projectImage").c_str(), current, options) && !current.empty())
            placeImage(current, std::nullopt, uid);
    }
    bool keep = w.at("keepAspect") != false;
    if (checkField(tr("sceneEditor.keepAspect").c_str(), keep))
        commit(scene::updateWidget(*m_doc, uid, {{"keepAspect", keep ? Json() : Json(false)}}));
    std::string src = w.text("src");
    if (textField(tr("sceneEditor.imagePath").c_str(), src))
        commit(scene::updateWidget(*m_doc, uid, {{"src", std::string(base::trim(src))}}));
    if (!w.text("src").empty() && !w.text("src").starts_with('/') && !file)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, palette().warnText);
        ImGui::TextWrapped("%s", tr("sceneEditor.imageNotInProject").c_str());
        ImGui::PopStyleColor();
    }
    if (file)
    {
        // Size and memory: the hub keeps the PNG and its pixels while the scene is shown.
        const auto size = imageSize(file->content);
        std::string info = (size ? std::to_string(size->first) + " × " + std::to_string(size->second) + " px · " : std::string()) +
                           tr("desktop.scene.imageMemory", {{"file", fmt::format("{:.1f}", static_cast<double>(file->content.size()) / 1024)},
                                                           {"pixels", fmt::format("{:.1f}", size ? size->first * size->second * 2 / 1024.0 : 0.0)}});
        helpText(info);
        if (size && (size->first > scene::kScreenWidth || size->second > scene::kScreenHeight))
        {
            ImGui::PushStyleColor(ImGuiCol_Text, palette().warnText);
            ImGui::TextWrapped("%s", tr("desktop.scene.imageTooLarge").c_str());
            ImGui::PopStyleColor();
        }
    }
}

void SceneEditor::drawSceneProperties()
{
    // A copy: a change below replaces the scene, the rows point into this one.
    const SceneDoc doc = *m_doc;
    ImGui::PushFont(fonts().bold, kTextSize);
    ImGui::TextUnformatted(tr("sceneEditor.scene").c_str());
    ImGui::PopFont();
    ImGui::TextDisabled("%s", m_module.c_str());
    ImGui::Spacing();
    ImGui::BeginDisabled(m_readOnly);
    std::optional<ImU32> bg = colourOf(Json(doc.bg));
    if (colourField(tr("sceneEditor.background").c_str(), bg, true))
    {
        SceneDoc next = doc;
        next.bg = hexOf(bg.value_or(IM_COL32_BLACK));
        commit(std::move(next), "scene:bg");
    }
    ImGui::EndDisabled();
    std::string code = "import " + m_module + "\n" + m_module + ".show()";
    for (const SceneWidget& w : doc.widgets)
        if (scene::isEventKind(w.kind()))
        {
            code += "\n" + m_module + ".on(\"" + w.name() + "\", my_function)";
            break;
        }
    ImGui::Spacing();
    codeUsage(code);
    ImGui::Spacing();
    if (m_module.find('.') != std::string::npos)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, palette().warnText);
        helpText(tr("sceneEditor.nestedWarning", {{"module", m_module}}));
        ImGui::PopStyleColor();
    }
    helpText(tr("sceneEditor.timerNote"));
}

} // namespace b2op::ui
