#include "ui/Widgets.h"

#include "ui/FramePacer.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"

#include "i18n/Translations.h"

#include <fmt/format.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <charconv>
#include <cmath>

namespace b2op::ui
{

using i18n::tr;

namespace
{

constexpr ImU32 kDangerFill = IM_COL32(185, 28, 28, 255);
constexpr ImU32 kTransparent = IM_COL32(0, 0, 0, 0);

/// Pushes the font size for small text; restores it at the end of the scope.
class SmallText
{
  public:
    explicit SmallText(bool small = true) { ImGui::PushFont(nullptr, small ? kSmallTextSize : 0); }
    ~SmallText() { ImGui::PopFont(); }
    SmallText(const SmallText&) = delete;
    SmallText& operator=(const SmallText&) = delete;
};

class Disabled
{
  public:
    explicit Disabled(bool disabled) { ImGui::BeginDisabled(disabled); }
    ~Disabled() { ImGui::EndDisabled(); }
    Disabled(const Disabled&) = delete;
    Disabled& operator=(const Disabled&) = delete;
};

ImVec2 textSize(std::string_view text)
{
    return ImGui::CalcTextSize(text.data(), text.data() + text.size());
}

void drawText(ImVec2 at, ImU32 colour, std::string_view text)
{
    ImGui::GetWindowDrawList()->AddText(at, colour, text.data(), text.data() + text.size());
}

/// Text in the vertical middle of a box.
void drawCentred(const ImRect& box, float x, ImU32 colour, std::string_view text)
{
    drawText({x, std::floor(box.GetCenter().y - ImGui::GetFontSize() / 2)}, colour, text);
}

/// Width for a field: what SetNextItemWidth() said, else everything.
float takeItemWidth()
{
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool chosen = (g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) != 0;
    return chosen ? ImGui::CalcItemWidth() : ImGui::GetContentRegionAvail().x;
}

bool hasVisibleLabel(const char* label)
{
    return !visibleLabel(label).empty();
}

std::string formatNumber(double value, double step)
{
    if (step == std::floor(step))
        return fmt::format("{:.0f}", value);
    std::string text = fmt::format("{:.3f}", value);
    text.erase(text.find_last_not_of('0') + 1);
    if (text.ends_with('.'))
        text.pop_back();
    return text;
}

std::optional<double> parseNumber(std::string text)
{
    // Hungarian and many others write 0,5.
    std::ranges::replace(text, ',', '.');
    const std::size_t first = text.find_first_not_of(" \t+");
    if (first == std::string::npos)
        return std::nullopt;
    double value = 0;
    const char* const end = text.data() + text.size();
    const auto [rest, error] = std::from_chars(text.data() + first, end, value);
    const bool onlySpaces = std::all_of(rest, end, [](char c) { return c == ' ' || c == '\t'; });
    if (error != std::errc{} || !onlySpaces || !std::isfinite(value))
        return std::nullopt;
    return value;
}

/// The text of the field that is being edited. There is only one at a time.
struct Draft
{
    ImGuiID owner = 0;
    std::string text;
};
Draft g_draft;

struct EditResult
{
    bool committed = false;
    std::string text;
};

/// InputText() that hands the text over when editing ends. `shown` is the stored value.
template <class Input>
EditResult editText(const std::string& shown, Input&& input)
{
    const ImGuiID id = ImGui::GetID("##value");
    const bool editing = g_draft.owner == id;
    std::string buffer = editing ? g_draft.text : shown;
    const bool entered = input(buffer);
    EditResult result;
    if (ImGui::IsItemActive())
    {
        g_draft = {id, buffer};
    }
    else if (editing)
    {
        // Escape has put the old text back into the buffer.
        g_draft = {};
        result = {buffer != shown, buffer};
    }
    if (entered && buffer != shown)
        result = {true, buffer};
    return result;
}

} // namespace

std::string_view visibleLabel(std::string_view label)
{
    return label.substr(0, label.find("##"));
}

std::string fitText(std::string_view text, float width)
{
    if (textSize(text).x <= width)
        return std::string(text);
    const float ellipsis = textSize("…").x;
    std::size_t low = 0;
    std::size_t high = text.size();
    while (low < high)
    {
        const std::size_t middle = (low + high + 1) / 2;
        if (textSize(text.substr(0, middle)).x + ellipsis <= width)
            low = middle;
        else
            high = middle - 1;
    }
    while (low > 0 && (static_cast<unsigned char>(text[low]) & 0xC0) == 0x80) // not inside a character
        --low;
    return std::string(text.substr(0, low)) + "…";
}

void tooltip(const std::string& text)
{
    if (text.empty())
        return;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(px(360));
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void drawTabScrollbar(ImGuiTabBar& bar)
{
    const ImGuiID id = ImGui::GetID("##tabScroll");
    // ImGui scrolls to a tab that is clicked, but not to one in front because its window got the
    // focus: a file opened, Ctrl+Tab.
    ImGuiStorage& storage = *ImGui::GetStateStorage();
    if (static_cast<ImGuiID>(storage.GetInt(id)) != bar.SelectedTabId)
    {
        storage.SetInt(id, static_cast<int>(bar.SelectedTabId));
        bar.NextScrollToTabId = bar.SelectedTabId;
    }

    // ImGui keeps the scroll position between 0 and this.
    const float hidden = bar.WidthAllTabs - bar.BarRect.GetWidth();
    const float visible = bar.ScrollingRectMaxX - bar.ScrollingRectMinX;
    if (hidden < 1 || visible < 1)
        return;
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiWindow* window = ImGui::GetCurrentWindow();

    // Either wheel moves the tabs sideways while the mouse is over them.
    const bool hovered = g.HoveredWindow && g.HoveredWindow->RootWindowDockTree == window->RootWindowDockTree &&
                         ImGui::IsMouseHoveringRect(bar.BarRect.Min, bar.BarRect.Max);
    if (hovered)
    {
        const float wheel = g.IO.MouseWheel + g.IO.MouseWheelH;
        if (wheel != 0)
            bar.ScrollingTarget = std::clamp(bar.ScrollingTarget - wheel * ImGui::GetFontSize() * 4, 0.0f, hidden);
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, id);
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelX, id);
    }

    const ImRect track({bar.ScrollingRectMinX, bar.BarRect.Max.y - px(5)}, {bar.ScrollingRectMaxX, bar.BarRect.Max.y});
    auto scroll = static_cast<ImS64>(bar.ScrollingTarget);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarPadding, 0.0f);
    ImGui::ScrollbarEx(track, id, ImGuiAxis_X, &scroll, static_cast<ImS64>(visible),
                       static_cast<ImS64>(visible + hidden), ImDrawFlags_RoundCornersAll);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (ImGui::IsItemActive())
        bar.ScrollingTarget = bar.ScrollingAnim = static_cast<float>(scroll); // follows the mouse at once
}

// ── Buttons ──────────────────────────────────────────────────────────────────────────────

namespace
{

std::string buttonText(const std::string& label, const ButtonLook& look)
{
    return look.icon ? std::string(look.icon) + "  " + label : label;
}

ImVec2 buttonPadding(const ButtonLook& look)
{
    return look.small ? ImVec2(px(8), px(2)) : ImVec2(px(13), px(5));
}

} // namespace

float buttonWidth(const std::string& label, const ButtonLook& look)
{
    const SmallText size(look.small);
    return textSize(visibleLabel(buttonText(label, look))).x + 2 * buttonPadding(look).x;
}

bool button(const std::string& label, const ButtonLook& look)
{
    const Palette& p = palette();
    ImU32 fill = kTransparent;
    ImU32 hovered = p.hoverBg;
    ImU32 held = p.activeBg;
    ImU32 text = p.text;
    ImU32 border = p.border;
    switch (look.kind)
    {
    case ButtonKind::Default:
        break;
    case ButtonKind::Primary:
        fill = p.accent;
        text = p.accentText;
        border = mix(p.accent, IM_COL32_BLACK, 0.2f);
        break;
    case ButtonKind::Danger:
        fill = kDangerFill;
        text = IM_COL32_WHITE;
        border = mix(kDangerFill, IM_COL32_BLACK, 0.25f);
        break;
    case ButtonKind::Muted:
        text = p.dimText;
        break;
    }
    if (fill != kTransparent)
    {
        hovered = mix(fill, IM_COL32_WHITE, 0.12f);
        held = mix(fill, IM_COL32_BLACK, 0.15f);
    }

    const Disabled disabled(!look.enabled);
    const SmallText size(look.small);
    ImGui::PushStyleColor(ImGuiCol_Button, fill);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, held);
    ImGui::PushStyleColor(ImGuiCol_Text, text);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, buttonPadding(look));
    const bool pressed = ImGui::Button(buttonText(label, look).c_str());
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(5);
    if (look.tooltip)
        tooltip(look.tooltip);
    return pressed;
}

float iconButtonWidth()
{
    return px(26);
}

bool iconButton(const char* id, const char* icon, const std::string& tip, const IconButtonLook& look)
{
    const Palette& p = palette();
    const Disabled disabled(!look.enabled);
    const ImVec2 size(iconButtonWidth(), px(24));
    const bool pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    if (look.active || ImGui::IsItemActive())
        draw.AddRectFilled(box.Min, box.Max, ImGui::GetColorU32(p.activeBg), px(4));
    else if (ImGui::IsItemHovered())
        draw.AddRectFilled(box.Min, box.Max, ImGui::GetColorU32(p.hoverBg), px(4));
    const ImU32 colour = look.colour ? look.colour : look.active || ImGui::IsItemHovered() ? p.text : p.dimText;
    const float width = textSize(icon).x;
    drawCentred(box, std::floor(box.GetCenter().x - width / 2), ImGui::GetColorU32(colour), icon);
    ImGui::RenderNavCursor(box, ImGui::GetItemID());
    tooltip(tip);
    return pressed;
}

// ── Toolbar ──────────────────────────────────────────────────────────────────────────────

void beginToolbar(const char* id)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(6), px(3)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {px(4), 0});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, palette().panelAltBg);
    ImGui::BeginChild(id, {0, px(30)}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    // One line, until endToolbar().
    ImGui::GetCurrentWindow()->DC.LayoutType = ImGuiLayoutType_Horizontal;
}

void endToolbar()
{
    const ImVec2 from = ImGui::GetWindowPos();
    const ImVec2 to(from.x + ImGui::GetWindowWidth(), from.y + ImGui::GetWindowHeight());
    ImGui::GetWindowDrawList()->AddRectFilled({from.x, to.y - px(1)}, to, palette().border);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void toolbarSeparator()
{
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy({px(5), px(24)});
    ImGui::GetWindowDrawList()->AddRectFilled({at.x + px(2), at.y + px(4)}, {at.x + px(2) + px(1), at.y + px(20)},
                                              palette().border);
}

void toolbarRight(float width)
{
    const float x = ImGui::GetWindowWidth() - width - px(6);
    if (x > ImGui::GetCursorPosX())
        ImGui::SetCursorPosX(x);
}

// ── Fields ───────────────────────────────────────────────────────────────────────────────

void fieldLabel(const char* label)
{
    if (!hasVisibleLabel(label))
        return;
    const SmallText small;
    const std::string_view text = visibleLabel(label);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - px(3));
}

void fieldError(const std::string& error)
{
    if (error.empty())
        return;
    const SmallText small;
    ImGui::PushStyleColor(ImGuiCol_Text, palette().danger);
    ImGui::TextWrapped("%s", error.c_str());
    ImGui::PopStyleColor();
}

bool textField(const char* label, std::string& value, const TextFieldLook& look)
{
    ImGui::PushID(label);
    const float width = takeItemWidth();
    ImGui::BeginGroup();
    fieldLabel(label);
    std::string error;
    std::string draft = value;
    const EditResult edit = editText(value, [&](std::string& buffer) {
        if (look.validate && buffer != value)
            error = look.validate(buffer);
        ImGui::PushStyleColor(ImGuiCol_Border, error.empty() ? palette().border : palette().danger);
        ImGui::SetNextItemWidth(width);
        if (look.focus)
            ImGui::SetKeyboardFocusHere();
        const bool entered = ImGui::InputTextWithHint("##value", look.hint ? look.hint : "", &buffer,
                                                      ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopStyleColor();
        draft = buffer;
        return entered;
    });
    if (look.validate && draft != value)
        error = look.validate(draft);
    const bool changed = look.live ? draft != value : edit.committed && error.empty();
    if (changed)
        value = look.live ? draft : edit.text;
    if (ImGui::IsItemActive())
        fieldError(error);
    ImGui::EndGroup();
    ImGui::PopID();
    return changed;
}

bool textAreaField(const char* label, std::string& value, int rows)
{
    ImGui::PushID(label);
    const float width = takeItemWidth();
    ImGui::BeginGroup();
    fieldLabel(label);
    const float height = static_cast<float>(rows) * ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().FramePadding.y;
    const EditResult edit = editText(value, [&](std::string& buffer) {
        ImGui::InputTextMultiline("##value", &buffer, {width, height}, ImGuiInputTextFlags_WordWrap);
        return false;
    });
    if (edit.committed)
        value = edit.text;
    ImGui::EndGroup();
    ImGui::PopID();
    return edit.committed;
}

bool numberField(const char* label, double& value, const NumberFieldLook& look)
{
    ImGui::PushID(label);
    const float width = takeItemWidth();
    ImGui::BeginGroup();
    fieldLabel(label);
    const double before = value;
    const auto limited = [&](double number) {
        if (look.step == 1)
            number = std::round(number);
        return std::clamp(number, look.min, look.max);
    };

    ImGui::SetNextItemWidth(look.unit ? width - textSize(look.unit).x - px(6) : width);
    struct Step
    {
        double by = 0;
        static int callback(ImGuiInputTextCallbackData* data)
        {
            auto& self = *static_cast<Step*>(data->UserData);
            if (data->EventKey == ImGuiKey_UpArrow)
                self.by = 1;
            else if (data->EventKey == ImGuiKey_DownArrow)
                self.by = -1;
            return 0;
        }
    } step;
    const EditResult edit = editText(formatNumber(value, look.step), [&](std::string& buffer) {
        return ImGui::InputText("##value", &buffer,
                                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll |
                                    ImGuiInputTextFlags_CallbackHistory,
                                Step::callback, &step);
    });
    if (step.by != 0)
    {
        value = limited(parseNumber(g_draft.text).value_or(value) + step.by * look.step);
        g_draft.text = formatNumber(value, look.step);
        if (ImGuiInputTextState* state = ImGui::GetInputTextState(ImGui::GetItemID()))
            state->ReloadUserBufAndSelectAll();
    }
    else if (edit.committed)
    {
        if (const std::optional<double> number = parseNumber(edit.text))
            value = limited(*number);
    }
    if (look.unit)
    {
        ImGui::SameLine(0, px(6));
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", look.unit);
    }
    ImGui::EndGroup();
    ImGui::PopID();
    return value != before;
}

bool selectField(const char* label, std::string& value, std::span<const Option> options)
{
    ImGui::PushID(label);
    const float width = takeItemWidth();
    ImGui::BeginGroup();
    fieldLabel(label);
    const auto current = std::ranges::find(options, value, &Option::value);
    bool changed = false;
    ImGui::SetNextItemWidth(width);
    ImGui::PushStyleColor(ImGuiCol_Button, palette().inputBg);
    const bool open = ImGui::BeginCombo("##value", current == options.end() ? "" : current->label.c_str(),
                                        ImGuiComboFlags_HeightLarge | ImGuiComboFlags_NoArrowButton);
    ImGui::PopStyleColor();
    if (!open)
    {
        const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        drawCentred(box, box.Max.x - px(22), ImGui::GetColorU32(palette().dimText), icons::kChevronDown);
    }
    if (open)
    {
        for (const Option& option : options)
        {
            const bool selected = option.value == value;
            ImGui::PushID(option.value.data(), option.value.data() + option.value.size());
            if (ImGui::Selectable(option.label.c_str(), selected) && !selected)
            {
                value = option.value;
                changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndGroup();
    ImGui::PopID();
    return changed;
}

bool checkField(const char* label, bool& value)
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(3), px(3)});
    const bool changed = ImGui::Checkbox(label, &value);
    ImGui::PopStyleVar();
    return changed;
}

bool toggle(const char* id, bool& value)
{
    const Palette& p = palette();
    const ImVec2 size(px(34), px(18));
    const bool pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    if (pressed)
        value = !value;
    const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float radius = size.y / 2;
    const bool hovered = ImGui::IsItemHovered();
    const ImU32 track = value ? p.accent : mix(p.inputBg, p.dimText, 0.35f);
    draw.AddRectFilled(box.Min, box.Max, ImGui::GetColorU32(hovered ? mix(track, p.text, 0.15f) : track), radius);
    const float knob = value ? box.Max.x - radius : box.Min.x + radius;
    draw.AddCircleFilled({knob, box.Min.y + radius}, radius - px(3), ImGui::GetColorU32(IM_COL32_WHITE));
    ImGui::RenderNavCursor(box, ImGui::GetItemID());
    return pressed;
}

bool colourField(const char* label, std::optional<ImU32>& value, bool required)
{
    ImGui::PushID(label);
    bool changed = false;
    const std::string_view text = visibleLabel(label);
    const float right = ImGui::GetCursorPosX() + takeItemWidth();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    if (!value && required)
        value = IM_COL32_WHITE;
    if (value)
    {
        const std::string toDefault = tr("components.color.default");
        const float swatch = px(44);
        const float rest = required ? 0 : buttonWidth(toDefault, {.small = true}) + ImGui::GetStyle().ItemSpacing.x;
        ImGui::SameLine(right - swatch - rest);
        ImVec4 colour = ImGui::ColorConvertU32ToFloat4(*value);
        if (ImGui::ColorButton("##swatch", colour, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoTooltip,
                               {swatch, ImGui::GetFrameHeight()}))
            ImGui::OpenPopup("picker");
        if (ImGui::BeginPopup("picker"))
        {
            if (ImGui::ColorPicker3("##picker", &colour.x,
                                    ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview |
                                        ImGuiColorEditFlags_DisplayHex))
            {
                value = ImGui::ColorConvertFloat4ToU32({colour.x, colour.y, colour.z, 1});
                changed = true;
            }
            ImGui::EndPopup();
        }
        if (!required)
        {
            ImGui::SameLine();
            if (button(toDefault, {.kind = ButtonKind::Muted,
                                   .small = true,
                                   .tooltip = tr("components.color.useDefaultTitle").c_str()}))
            {
                value.reset();
                changed = true;
            }
        }
    }
    else
    {
        const std::string choose = tr("components.color.setColor");
        ImGui::SameLine(right - buttonWidth(choose, {.small = true}));
        if (button(choose, {.small = true}))
        {
            value = IM_COL32_WHITE;
            changed = true;
        }
    }
    ImGui::PopID();
    return changed;
}

bool searchField(const char* id, std::string& query, const std::string& hint, bool focus)
{
    ImGui::PushID(id);
    const float width = takeItemWidth();
    const std::string before = query;
    const float iconSpace = px(28);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {iconSpace, ImGui::GetStyle().FramePadding.y});
    ImGui::SetNextItemWidth(width);
    if (focus)
    {
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(false); // the text cursor shows enough
    }
    ImGui::SetNextItemAllowOverlap();
    ImGui::InputTextWithHint("##value", hint.c_str(), &query, ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::PopStyleVar();
    const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    drawCentred(box, at.x + px(7), palette().dimText, icons::kSearch);
    if (!query.empty())
    {
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos({box.Max.x - iconButtonWidth() - px(2), box.GetCenter().y - px(12)});
        if (iconButton("clear", icons::kX, {}))
            query.clear();
        ImGui::SetCursorScreenPos(after);
        ImGui::Dummy({0, 0});
    }
    ImGui::PopID();
    return query != before;
}

// ── Lists ────────────────────────────────────────────────────────────────────────────────

namespace
{

/// Delete, or with Shift for good.
bool deletePressed(bool& forGood)
{
    if (!ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        return false;
    const ImGuiKeyChord modifiers = ImGui::GetIO().KeyMods;
    forGood = modifiers == ImGuiMod_Shift;
    return forGood || modifiers == ImGuiMod_None;
}

} // namespace

RowEvents listRow(const char* id, const std::string& label, const RowLook& look)
{
    const Palette& p = palette();
    RowEvents events;
    ImGui::PushID(id);
    const float width = ImGui::GetContentRegionAvail().x;
    const float lineHeight = ImGui::GetTextLineHeight();
    const float padding = px(3);
    const float detailHeight = look.detail.empty() ? 0 : std::round(kSmallTextSize * scale()) + px(1);
    const ImVec2 size(width, lineHeight + detailHeight + 2 * padding);
    const float left = px(8) + static_cast<float>(look.depth) * px(14);
    const float actionsWidth = static_cast<float>(look.actions.size()) * iconButtonWidth();

    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::SetNextItemAllowOverlap();
    events.clicked = ImGui::InvisibleButton("row", size, ImGuiButtonFlags_EnableNav);
    const ImVec2 after = ImGui::GetCursorScreenPos();
    const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    const bool hovered = ImGui::IsMouseHoveringRect(box.Min, box.Max) &&
                         ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    events.doubleClicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    events.menu = (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ||
                  (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Menu));
    events.removed = ImGui::IsItemFocused() && deletePressed(events.removedForGood);

    ImDrawList& draw = *ImGui::GetWindowDrawList();
    if (look.selected)
        draw.AddRectFilled(box.Min, box.Max, p.activeBg);
    else if (hovered)
        draw.AddRectFilled(box.Min, box.Max, p.hoverBg);
    ImGui::RenderNavCursor(box, ImGui::GetItemID());

    float x = at.x + left;
    if (look.icon)
    {
        drawText({x, at.y + padding}, look.iconColour ? look.iconColour : p.dimText, look.icon);
        x += px(22);
    }
    float right = box.Max.x - px(8);
    const bool showActions = (hovered || look.keepActions) && !look.actions.empty();
    if (showActions)
    {
        right = box.Max.x - actionsWidth - px(4);
    }
    else if (!look.hint.empty())
    {
        const SmallText small;
        right -= textSize(look.hint).x;
        drawText({right, at.y + padding + px(1)}, p.dimText, look.hint);
        right -= px(8);
    }
    const std::string shown = fitText(label, right - x);
    drawText({x, at.y + padding}, look.dim ? p.dimText : p.text, shown);
    if (shown != label)
        tooltip(label);
    if (!look.detail.empty())
    {
        const SmallText small;
        drawText({x, at.y + padding + lineHeight + px(1)}, p.dimText, fitText(look.detail, right - x));
    }

    if (showActions)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
        ImGui::SetCursorScreenPos({box.Max.x - actionsWidth - px(4), box.GetCenter().y - px(12)});
        for (int i = 0; i < static_cast<int>(look.actions.size()); ++i)
        {
            const RowAction& action = look.actions[static_cast<std::size_t>(i)];
            ImGui::PushID(i);
            if (i > 0)
                ImGui::SameLine();
            if (iconButton("action", action.icon, action.tooltip, {.enabled = action.enabled}))
                events.action = i;
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        ImGui::SetCursorScreenPos(after);
        ImGui::Dummy({0, 0});
    }
    ImGui::PopID();
    return events;
}

void TreeView::startRename(const std::string& id, const std::string& name)
{
    m_renaming = id;
    m_draft = name;
    m_focusRename = true;
}

void TreeView::drawRename(Events& events, float width)
{
    if (m_focusRename)
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(width);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(4), px(1)});
    ImGui::PushStyleColor(ImGuiCol_Border, palette().accent);
    const bool entered = ImGui::InputText("##rename", &m_draft, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (ImGui::IsItemActivated())
    {
        // Only the name, not the extension.
        if (ImGuiInputTextState* state = ImGui::GetInputTextState(ImGui::GetItemID()))
        {
            const std::size_t dot = m_draft.rfind('.');
            state->SetSelection(0, static_cast<int>(dot == std::string::npos || dot == 0 ? m_draft.size() : dot));
        }
    }
    if (m_focusRename)
    {
        m_focusRename = false;
        return;
    }
    if (!entered && !ImGui::IsItemDeactivated())
        return;
    if (!ImGui::IsKeyPressed(ImGuiKey_Escape) && m_draft.find_first_not_of(' ') != std::string::npos)
    {
        events.renamed = m_renaming;
        events.newName = m_draft;
    }
    m_renaming.clear();
}

namespace
{

/// Label pieces from `x` on, cut with "…" at `right`.
void drawParts(ImVec2 at, float right, std::span<const TreeView::Part> parts)
{
    using Look = TreeView::Part::Look;
    const Palette& p = palette();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float height = ImGui::GetFontSize();
    float x = at.x;
    for (const TreeView::Part& part : parts)
    {
        if (x >= right)
            break;
        std::string text = part.text;
        float width = textSize(text).x;
        if (x + width > right)
        {
            text = fitText(text, right - x);
            width = textSize(text).x;
        }
        const ImVec2 from(x, at.y - px(1));
        const ImVec2 to(x + width, at.y + height + px(1));
        ImU32 colour = p.text;
        switch (part.look)
        {
        case Look::Plain:
            break;
        case Look::Dim:
            colour = p.dimText;
            break;
        case Look::Match:
            draw.AddRectFilled(from, to, IM_COL32(234, 92, 0, 85), px(2));
            break;
        case Look::Removed:
            draw.AddRectFilled(from, to, IM_COL32(255, 0, 0, 64), px(2));
            break;
        case Look::Added:
            draw.AddRectFilled(from, to, IM_COL32(156, 204, 44, 72), px(2));
            break;
        }
        drawText({x, at.y}, colour, text);
        if (part.look == Look::Removed)
        {
            const float y = std::floor(at.y + height * 0.55f);
            draw.AddRectFilled({x, y}, {x + width, y + std::max(1.0f, px(1))}, p.text);
        }
        x += width;
    }
}

} // namespace

TreeView::Events TreeView::draw(const char* payload, std::span<const Row> rows)
{
    const Palette& p = palette();
    Events events;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    for (const Row& row : rows)
    {
        ImGui::PushID(row.id.c_str());
        const float indent = px(6) + static_cast<float>(row.depth) * px(14);
        const float textX = indent + px(16) + (row.icon ? px(22) : 0);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const ImRect box(at, {at.x + width, at.y + ImGui::GetTextLineHeight() + px(5)});
        ImDrawList& draw = *ImGui::GetWindowDrawList();

        const bool renaming = row.id == m_renaming;
        bool showActions = false;
        if (!renaming)
        {
            // The buttons of the actions come later, on top of it.
            if (!row.actions.empty())
                ImGui::SetNextItemAllowOverlap();
            if (ImGui::InvisibleButton("row", box.GetSize(), ImGuiButtonFlags_EnableNav))
            {
                m_selection = row.id;
                events.selected = row.id;
                events.onArrow = row.folder && ImGui::GetIO().MouseClickedPos[0].x < at.x + indent + px(16);
                if (row.folder && (events.onArrow || ImGui::GetIO().MouseClickedLastCount[0] < 2))
                    events.toggled = row.id;
            }
            const bool focused = ImGui::IsItemFocused();
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !row.folder)
                events.activated = row.id;
            if (focused && !row.folder && ImGui::IsKeyPressed(ImGuiKey_Enter, false))
                events.activated = row.id;
            if (focused && row.folder &&
                ImGui::IsKeyPressed(row.open ? ImGuiKey_LeftArrow : ImGuiKey_RightArrow, false))
                events.toggled = row.id;
            if ((ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ||
                (focused && ImGui::IsKeyPressed(ImGuiKey_Menu, false)))
            {
                m_selection = row.id;
                events.menu = row.id;
            }
            if (focused && deletePressed(events.removedForGood))
                events.removed = row.id;
            if (focused && row.renamable && ImGui::IsKeyPressed(ImGuiKey_F2, false))
                startRename(row.id, row.label);
            if (!row.tooltip.empty())
                tooltip(row.tooltip);
            const bool hovered =
                ImGui::IsItemHovered() || (!row.actions.empty() && ImGui::IsMouseHoveringRect(box.Min, box.Max) &&
                                           ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem));
            showActions = !row.actions.empty() && (hovered || focused || row.id == m_selection);

            if (row.id == m_selection)
                draw.AddRectFilled(box.Min, box.Max, p.activeBg);
            else if (hovered)
                draw.AddRectFilled(box.Min, box.Max, p.hoverBg);
            ImGui::RenderNavCursor(box, ImGui::GetItemID());

            if (row.draggable && ImGui::BeginDragDropSource())
            {
                ImGui::SetDragDropPayload(payload, row.id.c_str(), row.id.size() + 1);
                ImGui::TextUnformatted((std::string(row.icon ? row.icon : "") + " " + row.label).c_str());
                ImGui::EndDragDropSource();
            }
            if (row.folder && ImGui::BeginDragDropTarget())
            {
                if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload(payload))
                {
                    events.dropped = static_cast<const char*>(dropped->Data);
                    events.dropTarget = row.id;
                }
                ImGui::EndDragDropTarget();
            }
        }

        const float y = std::floor(box.GetCenter().y - ImGui::GetFontSize() / 2);
        if (row.folder)
            drawText({at.x + indent - px(2), y}, p.dimText, row.open ? icons::kChevronDown : icons::kChevronRight);
        if (row.icon)
            drawText({at.x + indent + px(16), y}, row.iconColour ? row.iconColour : p.dimText, row.icon);
        if (renaming)
        {
            ImGui::SetCursorScreenPos({at.x + textX - px(4), at.y});
            drawRename(events, width - textX - px(4));
            ImGui::SetCursorScreenPos({at.x, box.Max.y});
            ImGui::Dummy({0, 0});
        }
        else
        {
            float right = box.Max.x - px(8);
            if (row.mark)
            {
                draw.AddCircleFilled({right - px(3), box.GetCenter().y}, px(3), row.mark);
                right -= px(12);
            }
            if (showActions)
            {
                const float size = box.GetHeight();
                right += px(6);
                for (auto action = row.actions.rbegin(); action != row.actions.rend(); ++action)
                {
                    right -= size;
                    ImGui::SetCursorScreenPos({right, box.Min.y});
                    if (ImGui::InvisibleButton(action->id.c_str(), {size, size}))
                    {
                        events.action = action->id;
                        events.actionRow = row.id;
                    }
                    const bool on = ImGui::IsItemHovered();
                    const ImRect button(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                    if (on)
                        draw.AddRectFilled({button.Min.x + px(1), button.Min.y + px(1)},
                                           {button.Max.x - px(1), button.Max.y - px(1)}, p.hoverBg, px(3));
                    const char* icon = action->icon ? action->icon : "";
                    drawText({std::floor(button.GetCenter().x - textSize(icon).x / 2), y}, on ? p.text : p.dimText,
                             icon);
                    tooltip(action->tooltip);
                }
                right -= px(4);
                ImGui::SetCursorScreenPos({at.x, box.Max.y});
                ImGui::Dummy({0, 0});
            }
            else if (!row.hint.empty())
            {
                const SmallText small;
                right -= textSize(row.hint).x;
                drawText({right, y + px(1)}, p.dimText, row.hint);
                right -= px(6);
            }
            if (row.parts.empty())
                drawText({at.x + textX, y}, p.text, fitText(row.label, right - at.x - textX));
            else
                drawParts({at.x + textX, y}, right, row.parts);
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    return events;
}

// ── Layout ───────────────────────────────────────────────────────────────────────────────

bool splitter(const char* id, float& size, float min, float max, bool vertical, bool fromEnd)
{
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float thickness = px(5);
    ImGui::InvisibleButton(id, vertical ? ImVec2(thickness, available.y) : ImVec2(available.x, thickness));
    const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    const bool held = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    if (held || hovered)
        ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    const float before = size;
    if (held)
    {
        const float moved = vertical ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y;
        size = std::clamp(size + (fromEnd ? -moved : moved) / scale(), min, max);
    }
    const ImVec2 centre = box.GetCenter();
    const float half = held || hovered ? px(1) : 0.5f;
    const ImU32 colour = held || hovered ? palette().accent : palette().border;
    if (vertical)
        ImGui::GetWindowDrawList()->AddRectFilled({centre.x - half, box.Min.y}, {centre.x + half, box.Max.y}, colour);
    else
        ImGui::GetWindowDrawList()->AddRectFilled({box.Min.x, centre.y - half}, {box.Max.x, centre.y + half}, colour);
    return size != before;
}

// ── Texts and signs ──────────────────────────────────────────────────────────────────────

void sectionTitle(const std::string& title)
{
    ImGui::PushFont(fonts().bold, kSmallTextSize);
    ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
    ImGui::TextUnformatted(title.c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void helpText(const std::string& text)
{
    richText(text, {.colour = palette().dimText, .size = kSmallTextSize});
}

bool emptyNote(const std::string& text, const char* icon, const std::string& action)
{
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float width = std::min(available.x, px(260));
    const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, width);
    const float iconSize = icon ? px(30) : 0;
    const float top = std::max(0.0f, (available.y - size.y - iconSize) * 0.4f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float start = ImGui::GetCursorPosX();
    if (icon)
    {
        // Whole pixels, or the glyph is stretched from the rounded size and blurs.
        const float glyphSize = std::round(iconSize * 0.8f);
        const ImVec2 measured = fonts().regular->CalcTextSizeA(glyphSize, FLT_MAX, 0, icon);
        ImGui::GetWindowDrawList()->AddText(fonts().regular, glyphSize,
                                            {std::floor(at.x + (available.x - measured.x) / 2), at.y + top},
                                            withAlpha(palette().dimText, 0.6f), icon);
    }
    ImGui::SetCursorPos({ImGui::GetCursorPosX() + std::floor((available.x - size.x) / 2),
                         ImGui::GetCursorPosY() + std::floor(top + iconSize)});
    ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    if (action.empty())
        return false;
    ImGui::Dummy({0, px(4)});
    const ButtonLook look{.small = true};
    ImGui::SetCursorPosX(start + std::max(0.0f, std::floor((available.x - buttonWidth(action, look)) / 2)));
    return button(action, look);
}

void warningBox(const std::string& text)
{
    const Palette& p = palette();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.warnBg);
    ImGui::PushStyleColor(ImGuiCol_Border, p.warnBorder);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(10), px(6)});
    ImGui::BeginChild(ImGui::GetID(text.c_str()), {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    richText(text, {.colour = p.warnText});
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
}

void badge(const std::string& text, BadgeKind kind)
{
    const Palette& p = palette();
    ImU32 colour = p.dimText;
    if (kind == BadgeKind::Accent)
        colour = mix(p.accent, p.text, isDark() ? 0.45f : 0);
    else if (kind == BadgeKind::Good)
        colour = p.okText;
    else if (kind == BadgeKind::Bad)
        colour = p.danger;
    const SmallText small;
    const ImVec2 size = textSize(text);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 to(at.x + size.x + px(12), at.y + size.y + px(2));
    ImGui::Dummy({to.x - at.x, to.y - at.y});
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(at, to, withAlpha(colour, 0.16f), px(9));
    draw.AddText({at.x + px(6), at.y + px(1)}, colour, text.c_str());
}

void spinner()
{
    const float size = ImGui::GetFontSize();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy({size, size});
    if (!ImGui::IsItemVisible())
        return;
    const float turn = static_cast<float>(std::fmod(ImGui::GetTime() / 0.9, 1.0)) * 2 * IM_PI;
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const ImVec2 centre(at.x + size / 2, at.y + size / 2);
    draw.PathArcTo(centre, size * 0.36f, turn, turn + IM_PI * 1.4f, 20);
    draw.PathStroke(palette().accent, std::max(1.5f, size * 0.11f));
    wantFrameIn(1.0 / 30);
}

void progressBar(std::optional<float> fraction, float width)
{
    const Palette& p = palette();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float height = px(5);
    ImGui::Dummy({width, height});
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(at, {at.x + width, at.y + height}, mix(p.inputBg, p.dimText, 0.25f), height / 2);
    float from = 0;
    float to = std::clamp(fraction.value_or(0), 0.0f, 1.0f);
    if (!fraction)
    {
        const float t = static_cast<float>(std::fmod(ImGui::GetTime() / 1.4, 1.0)) * 1.3f;
        from = std::clamp(t - 0.3f, 0.0f, 1.0f);
        to = std::min(t, 1.0f);
        wantFrameIn(1.0 / 30);
    }
    if (to > from)
        draw.AddRectFilled({at.x + from * width, at.y}, {at.x + to * width, at.y + height}, p.accent, height / 2);
}

} // namespace b2op::ui
