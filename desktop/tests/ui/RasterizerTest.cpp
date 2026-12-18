#include "ui/render/Rasterizer.h"

#include "Picture.h"
#include "UiHarness.h"
#include "benchmark/scenes.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <imgui_internal.h>

#include <doctest/doctest.h>

#include <limits>
#include <memory>

using namespace b2op;
using test::Picture;
using test::UiHarness;

namespace
{

ImDrawList& canvas()
{
    return *ImGui::GetBackgroundDrawList();
}

constexpr ImU32 kRed = IM_COL32(220, 40, 40, 255);
constexpr ImU32 kHalfBlue = IM_COL32(40, 80, 255, 128);

void fills()
{
    ImDrawList& d = canvas();
    d.AddRectFilled({10, 10}, {60, 40}, kRed);
    d.AddRectFilled({40, 25}, {90, 60}, kHalfBlue);
    d.AddRectFilled({10.5f, 50.5f}, {30.5f, 60.5f}, IM_COL32_WHITE); // between pixels
    d.AddRectFilledMultiColor({100, 10}, {180, 60}, kRed, IM_COL32_WHITE, kHalfBlue, IM_COL32_BLACK);
    d.AddRectFilled({10, 70}, {90, 110}, kRed, 12);
    d.AddCircleFilled({140, 90}, 25, kHalfBlue);
}

void clipping()
{
    ImDrawList& d = canvas();
    d.PushClipRect({20, 20}, {100, 70});
    d.AddRectFilled({0, 0}, {200, 120}, kRed);
    d.AddCircleFilled({100, 70}, 30, IM_COL32_WHITE);
    d.AddText({70, 25}, IM_COL32_WHITE, "cut off here");
    d.PushClipRect({50, 50}, {300, 300}, true);
    d.AddRectFilled({0, 0}, {200, 120}, kHalfBlue);
    d.PopClipRect();
    d.PushClipRect({80, 80}, {40, 40}); // turned inside out: nothing
    d.AddRectFilled({0, 0}, {200, 120}, IM_COL32_WHITE);
    d.PopClipRect();
    d.PopClipRect();
}

void lines()
{
    ImDrawList& d = canvas();
    d.AddLine({10, 10}, {190, 30}, IM_COL32_WHITE);
    d.AddLine({10, 20}, {60, 110}, kRed, 2.5f);
    d.AddRect({70, 40}, {120, 80}, IM_COL32_WHITE);
    d.AddRect({130, 40}, {185, 80}, kRed, 8, 1.5f);
    d.AddCircle({95, 100}, 12, kHalfBlue, 0, 3);
    d.AddBezierCubic({110, 110}, {140, 60}, {160, 130}, {190, 90}, IM_COL32_WHITE, 1);
}

void text()
{
    ImDrawList& d = canvas();
    d.AddText({6, 4}, IM_COL32_WHITE, "Árvíztűrő tükörfúrógép → ✓");
    d.AddText(ui::fonts().bold, ui::px(ui::kTitleSize), {6, 28}, kRed, "Bold ŐŰ");
    d.AddText(ui::fonts().code, ui::px(ui::kTextSize), {6, 60}, IM_COL32(120, 220, 160, 255), "def f(0O1lI): # ő");
    d.AddText({6, 88}, IM_COL32(255, 255, 255, 110), "see-through");
    d.AddText({130, 88}, IM_COL32_WHITE,
              (std::string(ui::icons::kPlay) + ui::icons::kUsb + ui::icons::kSettings).c_str());
}

void extremes()
{
    ImDrawList& d = canvas();
    constexpr float huge = 1e7f;
    d.AddRectFilled({-huge, 30}, {huge, 40}, kRed);
    d.AddTriangleFilled({-huge, -huge}, {huge, 60}, {-huge, huge}, kHalfBlue);
    d.AddRectFilled({50, 50}, {50, 90}, IM_COL32_WHITE);
    d.AddTriangleFilled({60, 60}, {60, 60}, {60, 60}, IM_COL32_WHITE);
    d.AddTriangleFilled({70, 70}, {80, 80}, {90, 90}, IM_COL32_WHITE);
    d.AddRectFilled({500, 500}, {600, 600}, IM_COL32_WHITE);
    d.AddLine({0, 0}, {0, 0}, IM_COL32_WHITE);
    d.AddRectFilled({100, 60}, {140, 100}, IM_COL32(255, 255, 255, 0));
}

struct Scene
{
    const char* name;
    void (*draw)();
};
constexpr Scene kScenes[] = {
    {"fills", fills}, {"clipping", clipping}, {"lines", lines}, {"text", text}, {"extremes", extremes}};

/// The same frame drawn by ImGui's own backend.
Picture drawnBySdl()
{
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    SDL_Surface* surface =
        SDL_CreateSurface(static_cast<int>(size.x), static_cast<int>(size.y), SDL_PIXELFORMAT_ARGB8888);
    SDL_Renderer* renderer = SDL_CreateSoftwareRenderer(surface);
    REQUIRE(renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);
    ImGui_ImplSDLRenderer3_NewFrame();
    const ImVec4 background = ImGui::ColorConvertU32ToFloat4(ui::palette().appBg);
    SDL_SetRenderDrawColorFloat(renderer, background.x, background.y, background.z, 1);
    SDL_RenderClear(renderer);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    SDL_RenderPresent(renderer);
    Picture picture{surface->w, surface->h, {}};
    for (int y = 0; y < surface->h; ++y)
    {
        const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(surface->pixels) +
                                                                 static_cast<std::ptrdiff_t>(y) * surface->pitch);
        picture.pixels.insert(picture.pixels.end(), row, row + surface->w);
    }
    ImGui_ImplSDLRenderer3_Shutdown();
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    return picture;
}

} // namespace

TEST_CASE("Scenes look like their reference pictures")
{
    for (const Scene& scene : kScenes)
    {
        UiHarness ui({200, 120});
        ui.content = scene.draw;
        const std::string problem = test::checkPicture(scene.name, ui.picture());
        CHECK_MESSAGE(problem.empty(), problem);
    }
}

TEST_CASE("The picture agrees with ImGui's own backend")
{
    // Not for lines and extremes: SDL's own software renderer drops thin smoothed lines and
    // overflows with huge shapes, which is why it is not used (graphics cards do neither).
    for (const Scene& scene : {Scene{"fills", fills}, Scene{"clipping", clipping}, Scene{"text", text}})
    {
        UiHarness ui({200, 120});
        ui.content = scene.draw;
        const Picture ours = ui.picture();
        ui.rasterizer().releaseTextures();
        const Picture theirs = drawnBySdl();
        // Edges are rounded differently. Gross mistakes would change areas.
        const test::Difference difference = test::compare(ours, theirs, 60);
        CAPTURE(std::string(scene.name));
        CAPTURE(difference.count);
        CHECK(difference.count < 200 * 120 / 50);
    }
}

TEST_CASE("Colours are stored and blended exactly")
{
    UiHarness ui({100, 100});
    ui.content = [] {
        canvas().AddRectFilled({0, 0}, {100, 100}, IM_COL32(10, 20, 30, 255));
        canvas().AddRectFilled({10, 10}, {20, 20}, IM_COL32(255, 0, 128, 255));
        canvas().AddRectFilled({30, 10}, {40, 20}, IM_COL32(255, 255, 255, 51));
    };
    const Picture picture = ui.picture();
    CHECK(picture.at(0, 0) == 0xFF0A141E);
    CHECK(picture.at(10, 10) == 0xFFFF0080);
    CHECK(picture.at(19, 19) == 0xFFFF0080);
    CHECK(picture.at(20, 20) == 0xFF0A141E);
    CHECK(picture.at(35, 15) == 0xFF3B434B); // a fifth of the way to white
}

TEST_CASE("Triangles that share edges cover every pixel once")
{
    UiHarness ui({130, 130});
    ui.content = [] {
        ImDrawList& d = canvas();
        d.Flags &= ~ImDrawListFlags_AntiAliasedFill;
        d.AddRectFilled({0, 0}, {130, 130}, IM_COL32_BLACK);
        // A fan around an odd point, half transparent: gaps would be dark, overlaps bright.
        const ImVec2 centre(61.3f, 70.7f);
        const ImVec2 rim[] = {{0, 0},     {47.1f, 0},   {130, 0}, {130, 33.9f},
                              {130, 130}, {71.7f, 130}, {0, 130}, {0, 55.5f}};
        for (int i = 0; i < 8; ++i)
            d.AddTriangleFilled(centre, rim[i], rim[(i + 1) % 8], IM_COL32(255, 255, 255, 128));
    };
    const Picture picture = ui.picture();
    int wrong = 0;
    for (const std::uint32_t pixel : picture.pixels)
        wrong += pixel != 0xFF808080;
    CHECK(wrong == 0);
}

TEST_CASE("Pictures keep their colours, in any size and rotated")
{
    UiHarness ui({200, 120});
    ImTextureData picture;
    picture.Create(ImTextureFormat_RGBA32, 4, 4);
    picture.UseColors = true;
    auto* pixels = static_cast<ImU32*>(picture.GetPixels());
    for (int i = 0; i < 16; ++i)
        pixels[i] = (i % 4 < 2) == (i / 4 < 2) ? IM_COL32(255, 0, 0, 255) : IM_COL32(0, 0, 255, 128);
    picture.SetStatus(ImTextureStatus_WantCreate);
    ImGui::RegisterUserTexture(&picture);
    ui.content = [&] {
        const ImTextureRef texture = picture.GetTexRef();
        canvas().AddImage(texture, {10, 10}, {14, 14});
        canvas().AddImage(texture, {20, 10}, {84, 74});
        canvas().AddImage(texture, {100, 10}, {140, 50}, {1, 0}, {0, 1}); // mirrored
        canvas().AddImage(texture, {100, 60}, {140, 100}, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, 128));
        canvas().AddImageQuad(texture, {170, 10}, {195, 35}, {170, 60}, {145, 35});
    };
    const Picture shown = ui.picture();
    CHECK(shown.at(10, 10) == 0xFFFF0000);
    CHECK(shown.at(21, 11) == 0xFFFF0000);
    CHECK(shown.at(139, 11) == 0xFFFF0000);
    const std::string problem = test::checkPicture("images", shown);
    CHECK_MESSAGE(problem.empty(), problem);

    // A changed picture is drawn again.
    pixels[0] = IM_COL32(0, 255, 0, 255);
    picture.Updates.push_back({0, 0, 1, 1});
    picture.UpdateRect = {0, 0, 1, 1};
    picture.SetStatus(ImTextureStatus_WantUpdates);
    CHECK(ui.picture().at(10, 10) == 0xFF00FF00);
    ImGui::UnregisterUserTexture(&picture);
}

TEST_CASE("Only changed tiles are drawn")
{
    UiHarness ui({640, 640});
    float x = 100;
    ui.content = [&] {
        fills();
        text();
        canvas().AddRectFilled({x, 300}, {x + 20, 320}, kRed);
    };
    ui.picture();
    CHECK(ui.draw().drawnTiles == 0);
    ui.frames(3);
    CHECK(ui.draw().drawnTiles == 0);

    x = 110; // stays in its tile (64…128, 256…320)
    ui.frames(1);
    const Picture before = ui.picture();
    x = 111;
    ui.frames(1);
    const auto changed = ui.rasterizer().render(*ImGui::GetDrawData(), ui::palette().appBg);
    REQUIRE(changed.size() == 1);
    CHECK(changed[0] == ui::PixelRect{64, 256, 192, 320});

    // The result is the same as drawing everything.
    const Picture partly = ui.picture();
    ui.rasterizer().invalidate();
    CHECK(test::compare(partly, ui.picture(), 0).count == 0);
    CHECK(test::compare(partly, before, 0).count > 0);
}

TEST_CASE("Display scales between whole numbers")
{
    UiHarness ui({200, 120});
    ImGui::GetIO().DisplayFramebufferScale = {1.5f, 1.5f};
    ui.content = [] {
        text();
        canvas().AddRectFilled({100, 60}, {120, 70}, kRed);
    };
    const Picture picture = ui.picture();
    CHECK(picture.width == 300);
    CHECK(picture.height == 180);
    CHECK(picture.at(150, 90) == 0xFFDC2828);
    CHECK(picture.at(179, 104) == 0xFFDC2828);
    const std::string problem = test::checkPicture("scale150", picture);
    CHECK_MESSAGE(problem.empty(), problem);
}

TEST_CASE("Resizing and empty windows")
{
    UiHarness ui({300, 200});
    ui.content = fills;
    ui.picture();
    ui.resize({0, 0});
    CHECK(ui.rasterizer().render(*ImGui::GetDrawData(), 0).empty());
    ui.resize({65, 1});
    CHECK(ui.picture().pixels.size() == 65);
    ui.resize({300, 200});
    CHECK(ui.picture().at(15, 15) == 0xFFDC2828);
}

TEST_CASE("The measured scenes")
{
    UiHarness ui({1920, 1080});
    ui.content = [] { benchmark::blockShapes(1); };
    ui.picture();
    CHECK(ui.rasterizer().statistics().primitives > 1000);
    ui.content = [] { benchmark::codeLines(1); };
    ui.picture();
    ui.content = [] { benchmark::fileList(1); };
    ui.picture();
    CHECK(ui.draw().drawnTiles == 0);
}

TEST_CASE("Several threads draw the same picture as one")
{
    UiHarness ui({1280, 720});
    ui.content = [] {
        benchmark::blockShapes(1);
        fills();
        text();
    };
    ui.rasterizer().setThreads(1);
    CHECK(ui.rasterizer().threads() == 1);
    const Picture one = ui.picture();
    const int primitives = ui.rasterizer().statistics().primitives;

    ui.rasterizer().setThreads(ui::Rasterizer::kMaxThreads);
    CHECK(ui.rasterizer().threads() == ui::Rasterizer::kMaxThreads);
    // The same primitives: no tile changed.
    CHECK(ui.draw().drawnTiles == 0);
    CHECK(ui.rasterizer().statistics().primitives == primitives);
    ui.rasterizer().invalidate();
    const Picture several = ui.picture();
    CHECK(ui.rasterizer().statistics().drawnTiles == ui.rasterizer().statistics().tiles);
    CHECK(test::compare(one, several, 0).count == 0);
}

TEST_CASE("Long draw commands are read in pieces without splitting rectangles")
{
    UiHarness ui({640, 640});
    constexpr int kRectangles = 5000;
    ui.content = [] {
        ImDrawList& d = canvas();
        d.Flags &= ~ImDrawListFlags_AntiAliasedFill;
        // One triangle first, so that the pieces' boundaries fall anywhere.
        d.AddTriangleFilled({1, 1}, {5, 1}, {1, 5}, kRed);
        for (int i = 0; i < kRectangles; ++i)
        {
            const float x = static_cast<float>(i % 100) * 6, y = 10 + static_cast<float>(i / 100) * 6;
            d.AddRectFilled({x, y}, {x + 4, y + 4}, i % 2 ? kRed : kHalfBlue);
        }
    };
    for (const int threads : {1, ui::Rasterizer::kMaxThreads})
    {
        ui.rasterizer().setThreads(threads);
        const Picture picture = ui.picture();
        CHECK(ui.rasterizer().statistics().primitives == kRectangles + 1);
        CHECK(picture.at(2, 2) == 0xFFDC2828);
        CHECK(picture.at(6 * 99 + 2, 10 + 6 * 49 + 2) == 0xFFDC2828);
    }
}
