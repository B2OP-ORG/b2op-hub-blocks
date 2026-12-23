#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace b2op::ui
{

/// Icon of a widget kind (the web app's KIND_ICON).
const char* kindIcon(std::string_view kind);
/// Translated name of a kind; the kind itself for one of a newer version.
std::string kindLabel(std::string_view kind);

struct PaletteCategory
{
    std::string id;
    std::vector<std::string> kinds;
};
/// The palette's groups (the web app's PALETTE_CATEGORIES, plus the shapes).
const std::vector<PaletteCategory>& paletteCategories();

} // namespace b2op::ui
