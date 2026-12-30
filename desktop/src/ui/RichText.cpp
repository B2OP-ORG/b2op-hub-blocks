#include "ui/RichText.h"

#include "i18n/RichText.h"
#include "ui/Look.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <vector>

namespace b2op::ui
{

namespace
{

/// Part that is never broken: a word with the looks of its pieces.
struct Piece
{
    std::string_view text;
    const i18n::TextSpan* span;
    float width;
};

} // namespace

void richText(std::string_view source, const RichTextLook& look)
{
    const std::vector<i18n::TextSpan> spans = i18n::parseRichText(source);
    // Whole pixels: ImGui rasterises at the rounded size and would stretch the glyphs otherwise.
    const float size = look.size > 0 ? std::round(look.size * scale()) : ImGui::GetFontSize();
    const float available = look.width > 0 ? look.width : std::max(ImGui::GetContentRegionAvail().x, px(60));
    const ImU32 colour = look.colour ? look.colour : palette().text;
    const float lineHeight = std::round(size * 1.18f);
    const float space = fonts().regular->CalcTextSizeA(size, FLT_MAX, 0, " ").x;
    const float codePadding = px(3);

    const auto fontOf = [](const i18n::TextSpan& span) {
        // There is no italic font: what is emphasised is bold.
        return span.code ? fonts().code : span.bold || span.italic ? fonts().bold : fonts().regular;
    };
    const auto sizeOf = [&](const i18n::TextSpan& span) { return span.code ? std::round(size * 0.92f) : size; };

    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    float x = 0;
    float y = 0;
    float widest = 0;
    std::vector<Piece> word;
    float wordWidth = 0;
    bool spaceBefore = false;

    const auto flush = [&] {
        if (word.empty())
            return;
        const float gap = spaceBefore && x > 0 ? space : 0;
        if (x > 0 && x + gap + wordWidth > available)
        {
            x = 0;
            y += lineHeight;
        }
        else
        {
            x += gap;
        }
        for (const Piece& piece : word)
        {
            const ImVec2 at(origin.x + x, origin.y + y);
            const float pieceSize = sizeOf(*piece.span);
            float indent = 0;
            if (piece.span->code)
            {
                indent = codePadding;
                draw.AddRectFilled({at.x, at.y + px(1)}, {at.x + piece.width, at.y + lineHeight - px(1)},
                                   palette().inputBg, px(3));
            }
            draw.AddText(fontOf(*piece.span), pieceSize, {at.x + indent, at.y + (size - pieceSize) / 2}, colour,
                         piece.text.data(), piece.text.data() + piece.text.size());
            x += piece.width;
        }
        widest = std::max(widest, x);
        word.clear();
        wordWidth = 0;
        spaceBefore = false;
    };

    for (const i18n::TextSpan& span : spans)
    {
        std::string_view text = span.text;
        while (!text.empty())
        {
            if (text.front() == '\n')
            {
                flush();
                x = 0;
                y += lineHeight;
                spaceBefore = false;
                text.remove_prefix(1);
                continue;
            }
            if (text.front() == ' ')
            {
                flush();
                spaceBefore = true;
                text.remove_prefix(1);
                continue;
            }
            const std::string_view part = text.substr(0, text.find_first_of(" \n"));
            const float width =
                fontOf(span)->CalcTextSizeA(sizeOf(span), FLT_MAX, 0, part.data(), part.data() + part.size()).x +
                (span.code ? 2 * codePadding : 0);
            word.push_back({part, &span, width});
            wordWidth += width;
            text.remove_prefix(part.size());
        }
    }
    flush();
    ImGui::Dummy({widest, y + lineHeight});
}

} // namespace b2op::ui
