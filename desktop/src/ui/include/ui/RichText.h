#pragma once

#include <string_view>

namespace b2op::ui
{

struct RichTextLook
{
    /// Colour of ordinary text; 0 for the palette's.
    unsigned colour = 0;
    /// Before scaling; 0 for the current size.
    float size = 0;
    /// 0 for the available width.
    float width = 0;
};

/// Draws a text from the catalogs with its <b>, <i> and <code> parts, wrapped to the width.
void richText(std::string_view text, const RichTextLook& look = {});

} // namespace b2op::ui
