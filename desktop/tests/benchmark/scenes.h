#pragma once

#include "ui/Icons.h"
#include "ui/Look.h"

#include <imgui.h>

#include <cmath>
#include <cstdio>

// The three pictures the renderer is measured with. `seed` changes every part of them a
// little, so that nothing can be reused from the frame before.
namespace b2op::benchmark
{

inline void fileList(int seed)
{
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    for (int side = 0; side < 2; ++side)
    {
        ImGui::SetNextWindowPos({static_cast<float>(side) * size.x / 2, 0});
        ImGui::SetNextWindowSize({size.x / 2, size.y});
        ImGui::Begin(side ? "Right" : "Left", nullptr, ImGuiWindowFlags_NoSavedSettings);
        for (int i = 0; i < 42; ++i)
        {
            char label[80];
            std::snprintf(label, sizeof label, "%s  file_%03d_%d.py", ui::icons::kFileCode, i, seed % 10);
            ImGui::Selectable(label, i == seed % 42);
        }
        ImGui::End();
    }
}

inline void codeLines(int seed)
{
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("Code", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar);
    ImGui::PushFont(ui::fonts().code, 0);
    const ui::Palette& p = ui::palette();
    const ImU32 colours[] = {p.text, p.dimText, p.accent, p.danger, p.okText};
    static const char* const words[] = {"import",      "hub", "for",      "motor", "in",
                                        "range(100):", "=",   "\"text\"", "#",     "x"};
    for (int line = 0; line < 45; ++line)
    {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(p.dimText), "%4d ", line + seed % 100);
        for (int word = 0; word < 16; ++word)
        {
            ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
            ImGui::PushStyleColor(ImGuiCol_Text, colours[static_cast<unsigned>(line + word + seed) % 5]);
            ImGui::TextUnformatted(words[static_cast<unsigned>(line * 7 + word * 3 + seed) % 10]);
            ImGui::PopStyleColor();
        }
    }
    ImGui::PopFont();
    ImGui::End();
}

inline void blockShapes(int seed)
{
    ImDrawList& draw = *ImGui::GetBackgroundDrawList();
    for (int i = 0; i < 150; ++i)
    {
        const float x = 20 + static_cast<float>(i % 10) * 185 + static_cast<float>(seed % 7);
        const float y = 20 + static_cast<float>(i / 10) * 70;
        const float w = 170;
        const float h = 52;
        const float r = 6;
        draw.PathClear();
        draw.PathArcToFast({x + r, y + r}, r, 6, 9);
        draw.PathLineTo({x + 24, y});
        draw.PathLineTo({x + 30, y + 7});
        draw.PathLineTo({x + 44, y + 7});
        draw.PathLineTo({x + 50, y});
        draw.PathArcToFast({x + w - r, y + r}, r, 9, 12);
        draw.PathArcToFast({x + w - r, y + h - r}, r, 0, 3);
        draw.PathLineTo({x + 50, y + h});
        draw.PathLineTo({x + 44, y + h + 7});
        draw.PathLineTo({x + 30, y + h + 7});
        draw.PathLineTo({x + 24, y + h});
        draw.PathArcToFast({x + r, y + h - r}, r, 3, 6);
        const ImU32 colour = IM_COL32(60 + i % 5 * 40, 120 + i % 3 * 40, 200 - i % 4 * 30, 255);
        const ImVector<ImVec2> outline = draw._Path;
        draw.PathFillConcave(colour);
        draw.AddPolyline(outline.Data, outline.Size, ui::mix(colour, IM_COL32_BLACK, 0.3f), 1.5f, ImDrawFlags_Closed);
        char label[40];
        std::snprintf(label, sizeof label, "move motor %d", i + seed);
        draw.AddText({x + 12, y + 16}, IM_COL32_WHITE, label);
        draw.AddRectFilled({x + 125, y + 14}, {x + 160, y + 38}, IM_COL32_WHITE, 12);
        draw.AddText({x + 134, y + 16}, IM_COL32_BLACK, "50");
    }
}

} // namespace b2op::benchmark
