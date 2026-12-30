#include "ui/Look.h"

#include "base/Log.h"
#include "editor/CodeTheme.h"

#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Json.h"
#include "base/Strings.h"

#include <imgui_freetype.h>

#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace b2op::ui
{

namespace
{

struct Look
{
    Palette dark{};
    Palette light{};
    Fonts fonts;
    bool isDark = true;
    float scale = 0; // not applied yet
    /// ImGui keeps pointers into these.
    std::array<std::string, 4> fontFiles;
};

Look g_look;

constexpr std::array<std::pair<const char*, ImU32 Palette::*>, 22> kColours{{
    {"appBg", &Palette::appBg},     {"panelBg", &Palette::panelBg},       {"panelAltBg", &Palette::panelAltBg},
    {"surface", &Palette::surface}, {"border", &Palette::border},         {"text", &Palette::text},
    {"dimText", &Palette::dimText}, {"accent", &Palette::accent},         {"accentText", &Palette::accentText},
    {"hoverBg", &Palette::hoverBg}, {"activeBg", &Palette::activeBg},     {"inputBg", &Palette::inputBg},
    {"danger", &Palette::danger},   {"dangerBg", &Palette::dangerBg},     {"warnText", &Palette::warnText},
    {"warnBg", &Palette::warnBg},   {"warnBorder", &Palette::warnBorder}, {"okText", &Palette::okText},
    {"overlay", &Palette::overlay}, {"shadow", &Palette::shadow},         {"menuBg", &Palette::menuBg},
    {"link", &Palette::link},
}};

/// "#rrggbbaa"
std::optional<ImU32> parseColour(const std::string& text)
{
    std::uint32_t value = 0;
    if (text.size() != 9 || text[0] != '#')
        return std::nullopt;
    const auto [end, error] = std::from_chars(text.data() + 1, text.data() + text.size(), value, 16);
    if (error != std::errc{} || end != text.data() + text.size())
        return std::nullopt;
    return IM_COL32(value >> 24, (value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
}

base::Result<Palette> readPalette(const base::Json& theme, const char* name)
{
    Palette result{};
    for (const auto& [key, member] : kColours)
    {
        std::optional<ImU32> colour;
        if (theme.contains(name) && theme[name].contains(key) && theme[name][key].is_string())
            colour = parseColour(theme[name][key].get<std::string>());
        if (!colour)
            return base::fail(base::errors::kInvalidJson, std::string("theme.json: ") + name + "." + key);
        result.*member = *colour;
    }
    return result;
}

void applyColours(const Palette& p, bool dark)
{
    ImGuiStyle& style = ImGui::GetStyle();
    if (dark)
        ImGui::StyleColorsDark(&style);
    else
        ImGui::StyleColorsLight(&style);

    const auto set = [&](ImGuiCol index, ImU32 colour) {
        style.Colors[index] = ImGui::ColorConvertU32ToFloat4(colour);
    };
    const ImU32 none = IM_COL32(0, 0, 0, 0);
    set(ImGuiCol_Text, p.text);
    set(ImGuiCol_TextDisabled, p.dimText);
    set(ImGuiCol_WindowBg, p.panelBg);
    set(ImGuiCol_ChildBg, none);
    set(ImGuiCol_PopupBg, p.menuBg);
    set(ImGuiCol_Border, p.border);
    set(ImGuiCol_BorderShadow, none);
    set(ImGuiCol_FrameBg, p.inputBg);
    set(ImGuiCol_FrameBgHovered, mix(p.inputBg, p.accent, 0.15f));
    set(ImGuiCol_FrameBgActive, mix(p.inputBg, p.accent, 0.25f));
    set(ImGuiCol_TitleBg, p.panelAltBg);
    set(ImGuiCol_TitleBgActive, p.panelAltBg);
    set(ImGuiCol_TitleBgCollapsed, p.panelAltBg);
    set(ImGuiCol_MenuBarBg, p.panelAltBg);
    set(ImGuiCol_ScrollbarBg, none);
    set(ImGuiCol_ScrollbarGrab, withAlpha(p.dimText, 0.35f));
    set(ImGuiCol_ScrollbarGrabHovered, withAlpha(p.dimText, 0.6f));
    set(ImGuiCol_ScrollbarGrabActive, withAlpha(p.dimText, 0.8f));
    set(ImGuiCol_CheckMark, p.accent);
    set(ImGuiCol_CheckboxSelectedBg, p.inputBg);
    set(ImGuiCol_SliderGrab, p.accent);
    set(ImGuiCol_SliderGrabActive, mix(p.accent, p.text, 0.25f));
    set(ImGuiCol_Button, none);
    set(ImGuiCol_ButtonHovered, p.hoverBg);
    set(ImGuiCol_ButtonActive, p.activeBg);
    set(ImGuiCol_Header, p.activeBg);
    set(ImGuiCol_HeaderHovered, p.hoverBg);
    set(ImGuiCol_HeaderActive, p.activeBg);
    set(ImGuiCol_Separator, p.border);
    set(ImGuiCol_SeparatorHovered, p.accent);
    set(ImGuiCol_SeparatorActive, p.accent);
    set(ImGuiCol_ResizeGrip, none);
    set(ImGuiCol_ResizeGripHovered, p.accent);
    set(ImGuiCol_ResizeGripActive, p.accent);
    set(ImGuiCol_InputTextCursor, p.text);
    set(ImGuiCol_Tab, p.panelAltBg);
    set(ImGuiCol_TabHovered, p.hoverBg);
    set(ImGuiCol_TabSelected, p.activeBg);
    set(ImGuiCol_TabSelectedOverline, p.accent);
    set(ImGuiCol_TabDimmed, p.panelAltBg);
    set(ImGuiCol_TabDimmedSelected, mix(p.panelBg, p.activeBg, 0.6f));
    set(ImGuiCol_TabDimmedSelectedOverline, none);
    set(ImGuiCol_DockingPreview, withAlpha(p.accent, 0.5f));
    set(ImGuiCol_DockingEmptyBg, p.appBg);
    set(ImGuiCol_TableHeaderBg, p.panelAltBg);
    set(ImGuiCol_TableBorderStrong, p.border);
    set(ImGuiCol_TableBorderLight, p.border);
    set(ImGuiCol_TextLink, p.link);
    set(ImGuiCol_TextSelectedBg, withAlpha(p.accent, 0.5f));
    set(ImGuiCol_DragDropTarget, p.accent);
    set(ImGuiCol_NavCursor, p.accent);
    set(ImGuiCol_NavWindowingHighlight, p.accent);
    set(ImGuiCol_NavWindowingDimBg, p.overlay);
    set(ImGuiCol_ModalWindowDimBg, p.overlay);
}

void applySizes(float factor)
{
    ImGuiStyle sizes;
    sizes.WindowPadding = {10, 8};
    sizes.FramePadding = {8, 4};
    sizes.ItemSpacing = {8, 6};
    sizes.ItemInnerSpacing = {6, 4};
    sizes.CellPadding = {6, 3};
    sizes.IndentSpacing = 14;
    sizes.ScrollbarSize = 12;
    sizes.GrabMinSize = 12;
    sizes.WindowRounding = 6;
    sizes.PopupRounding = 6;
    sizes.FrameRounding = 5;
    sizes.ChildRounding = 5;
    sizes.ScrollbarRounding = 6;
    sizes.GrabRounding = 4;
    sizes.TabRounding = 4;
    sizes.WindowBorderSize = 1;
    sizes.PopupBorderSize = 1;
    sizes.FrameBorderSize = 1;
    sizes.TabBarBorderSize = 1;
    sizes.TabBarOverlineSize = 2;
    sizes.DockingSeparatorSize = 2;
    sizes.WindowMenuButtonPosition = ImGuiDir_None;
    sizes.WindowTitleAlign = {0, 0.5f};
    sizes.SeparatorTextBorderSize = 1;
    // Drawn from geometry, not from a texture: the software renderer has a fast path for it.
    sizes.AntiAliasedLinesUseTex = false;
    sizes.ScaleAllSizes(factor);
    sizes.FontSizeBase = kTextSize;
    sizes.FontScaleMain = factor;

    ImGuiStyle& style = ImGui::GetStyle();
    std::copy(std::begin(style.Colors), std::end(style.Colors), std::begin(sizes.Colors));
    style = sizes;
}

} // namespace

namespace
{
std::filesystem::path g_resources;
} // namespace

const std::filesystem::path& resourcesPath()
{
    return g_resources;
}

base::Result<> loadLook(const std::filesystem::path& resources)
{
    g_resources = resources;
    const base::Result<base::Json> theme = base::readJsonFile(resources / "generated" / "theme.json");
    if (!theme)
        return base::fail(theme.error());
    const base::Result<Palette> dark = readPalette(*theme, "dark");
    const base::Result<Palette> light = readPalette(*theme, "light");
    if (!dark || !light)
        return base::fail(dark ? light.error() : dark.error());
    // The code editor's colours; without them it uses built-in ones.
    if (const base::Result<> code = loadCodeThemes(resources); !code)
        base::log::warning("Code editor colours: {}", code.error().detail);

    enum FontFile
    {
        Regular,
        Bold,
        Code,
        Icons
    };
    constexpr std::array names{"NotoSans-Regular.ttf", "NotoSans-SemiBold.ttf", "JetBrainsMonoNL-Regular.ttf",
                               "Lucide.ttf"};
    std::array<std::string, 4> files;
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        base::Result<std::string> content = base::readFile(resources / "fonts" / names[i]);
        if (!content)
            return base::fail(std::move(content.error()));
        files[i] = std::move(*content);
    }

    g_look.dark = *dark;
    g_look.light = *light;
    g_look.fontFiles = std::move(files);
    g_look.scale = 0;

    ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
    atlas.Clear();
    // Snapped to the pixel grid only vertically: sharp at small sizes, and the letters keep
    // their widths.
    atlas.FontLoaderFlags = ImGuiFreeTypeLoaderFlags_LightHinting;
    const auto add = [&](FontFile file, bool merge) {
        ImFontConfig config;
        config.FontDataOwnedByAtlas = false;
        config.MergeMode = merge;
        // Glyphs start at whole pixels in any case, so the software renderer can copy them.
        config.PixelSnapH = true;
        if (file == Icons)
        {
            // Icons fill their box; a little smaller they match the height of the letters.
            config.ExtraSizeScale = 0.88f;
            config.GlyphOffset.y = 0.12f * kTextSize;
        }
        std::string& data = g_look.fontFiles[file];
        return atlas.AddFontFromMemoryTTF(data.data(), static_cast<int>(data.size()), kTextSize, &config);
    };
    // Noto Sans has no arrows and check marks; the code font does.
    g_look.fonts.regular = add(Regular, false);
    add(Icons, true);
    add(Code, true);
    g_look.fonts.bold = add(Bold, false);
    add(Icons, true);
    add(Code, true);
    g_look.fonts.code = add(Code, false);
    add(Icons, true);
    return {};
}

void applyLook(bool dark, float newScale)
{
    if (dark == g_look.isDark && newScale == g_look.scale)
        return;
    g_look.isDark = dark;
    g_look.scale = newScale;
    applySizes(newScale);
    applyColours(palette(), dark);
}

const Palette& palette()
{
    return g_look.isDark ? g_look.dark : g_look.light;
}

const Fonts& fonts()
{
    return g_look.fonts;
}

bool isDark()
{
    return g_look.isDark;
}

float scale()
{
    return g_look.scale;
}

float px(float size)
{
    return std::round(size * g_look.scale);
}

ImU32 withAlpha(ImU32 colour, float alpha)
{
    const float value = static_cast<float>(colour >> IM_COL32_A_SHIFT) * alpha;
    return (colour & ~IM_COL32_A_MASK) | static_cast<ImU32>(std::lround(value)) << IM_COL32_A_SHIFT;
}

ImU32 mix(ImU32 a, ImU32 b, float amount)
{
    const ImVec4 from = ImGui::ColorConvertU32ToFloat4(a);
    const ImVec4 to = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32({from.x + (to.x - from.x) * amount, from.y + (to.y - from.y) * amount,
                                           from.z + (to.z - from.z) * amount, from.w + (to.w - from.w) * amount});
}

} // namespace b2op::ui
