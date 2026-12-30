#pragma once

#include "base/Result.h"

#include <imgui.h>

#include <filesystem>

// Colours, fonts and sizes of the whole interface. One set for the process, changed and read
// on the main thread only.
namespace b2op::ui
{

/// Colours by meaning, the same as in the web app (src/ui/theme.ts). Code uses these names,
/// never a colour value.
struct Palette
{
    ImU32 appBg;
    ImU32 panelBg;
    ImU32 panelAltBg;
    ImU32 surface;
    ImU32 border;
    ImU32 text;
    ImU32 dimText;
    ImU32 accent;
    ImU32 accentText;
    /// Links in running text.
    ImU32 link;
    ImU32 hoverBg;
    ImU32 activeBg;
    ImU32 inputBg;
    ImU32 danger;
    ImU32 dangerBg;
    ImU32 warnText;
    ImU32 warnBg;
    ImU32 warnBorder;
    ImU32 okText;
    ImU32 overlay;
    ImU32 shadow;
    ImU32 menuBg;
};

struct Fonts
{
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* code = nullptr;
};

/// Reads the two palettes (generated/theme.json) and the fonts (fonts/) from the resources
/// folder. Needs an ImGui context.
base::Result<> loadLook(const std::filesystem::path& resources);
/// The resources folder loadLook() read.
const std::filesystem::path& resourcesPath();

/// Applies the dark or light palette and the size of everything. `scale` is 1 on an ordinary
/// display; cheap when nothing changed.
void applyLook(bool dark, float scale);

const Palette& palette();
const Fonts& fonts();
bool isDark();
float scale();
/// A size for a display without scaling, in the current scale. Whole pixels.
float px(float size);

/// Font sizes before scaling, for ImGui::PushFont().
inline constexpr float kTextSize = 17;
inline constexpr float kSmallTextSize = 15;
inline constexpr float kTitleSize = 21;

/// `colour` with its alpha multiplied.
ImU32 withAlpha(ImU32 colour, float alpha);
/// Mix of two colours; 0 gives the first.
ImU32 mix(ImU32 a, ImU32 b, float amount);

} // namespace b2op::ui
