// Measures the software renderer with whole frames at 1920×1080.
//
//   b2op_benchmark           prints the times
//   b2op_benchmark --check   fails when a frame takes clearly longer than it should (CTest,
//                            release builds only)

#include "UiHarness.h"
#include "base/Files.h"
#include "editor/CodeEditor.h"
#include "scenes.h"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <vector>

using namespace b2op;

namespace
{

/// Milliseconds: the median of many frames, which ignores interruptions by other programs.
template <class Function>
double measure(Function&& function)
{
    std::vector<double> times;
    for (int i = 0; i < 60; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        function(i);
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::ranges::nth_element(times, times.begin() + 30);
    return times[30];
}

} // namespace

int main(int argc, char** argv)
{
    const bool check = argc > 1 && std::strcmp(argv[1], "--check") == 0;
    struct Scene
    {
        const char* name;
        void (*draw)(int);
        /// Generous: several times what a Ryzen 7 5700G needs.
        double limit;
    };
    const Scene scenes[] = {
        {"Two panels with a file list", benchmark::fileList, 25},
        {"45 lines of coloured code", benchmark::codeLines, 25},
        {"150 block shapes", benchmark::blockShapes, 40},
    };

    test::UiHarness ui({1920, 1080});
    bool slow = false;
    fmt::print("{:<30} {:>9} {:>9} {:>9} {:>9}   primitives\n", "1920x1080, ms per frame", "ImGui", "full", "same",
               "hover");
    for (const Scene& scene : scenes)
    {
        int seed = 0;
        ui.content = [&] { scene.draw(seed); };
        ui.frames(5);
        ui.draw();

        const double build = measure([&](int i) {
            seed = i;
            ui.frames(1);
        });
        // Everything changes: the worst case, for example scrolling.
        const double full = measure([&](int) {
            ui.rasterizer().invalidate();
            ui.draw();
        });
        // Nothing changes.
        const double same = measure([&](int) { ui.draw(); });
        // A highlight moves from line to line.
        ui.content = [&] {
            scene.draw(0);
            ImGui::GetForegroundDrawList()->AddRectFilled({100, 100 + static_cast<float>(seed % 20) * 24},
                                                          {400, 124 + static_cast<float>(seed % 20) * 24},
                                                          IM_COL32(255, 255, 255, 40));
        };
        double hover = 0;
        {
            std::vector<double> times;
            for (seed = 0; seed < 40; ++seed)
            {
                ui.frames(1);
                const auto start = std::chrono::steady_clock::now();
                ui.draw();
                times.push_back(
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
            std::ranges::nth_element(times, times.begin() + 20);
            hover = times[20];
        }
        fmt::print("{:<30} {:>9.2f} {:>9.2f} {:>9.2f} {:>9.2f}   {}\n", scene.name, build, full, same, hover,
                   ui.rasterizer().statistics().primitives);
        slow |= full > scene.limit || hover > scene.limit / 4;
    }

    // The code editor with a 5000-line file: scrolling, typing, and loading the biggest stub.
    {
        std::string text;
        for (int i = 0; i < 2500; ++i)
            text += fmt::format("def function_{}(value: int = {}) -> str:  # comment ő {}\n    return f\"{{value}}\" + 'x'\n",
                                i, i, i);
        ui::CodeEditor editor;
        editor.setText(text);
        ui.content = [&] {
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::Begin("code", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            editor.draw("##code");
            ImGui::End();
        };
        ui.frames(5);
        const double scroll = measure([&](int i) {
            editor.setCursor({static_cast<std::size_t>(i * 83 % 5000), 0});
            ui.frames(1);
            ui.rasterizer().invalidate();
            ui.draw();
        });
        const double type = measure([&](int i) {
            const lsp::Position at{2500, static_cast<std::size_t>(i % 10)};
            editor.applyEdits({{{at, at}, "x"}});
            ui.frames(1);
            ui.draw();
        });
        double load = 0;
        if (const base::Result<std::string> lvgl = base::readFile(B2OP_STUBS "/lvgl.pyi"))
        {
            const auto start = std::chrono::steady_clock::now();
            editor.setText(*lvgl);
            ui.frames(1);
            load = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
        fmt::print("{:<30} scroll {:.2f}, type {:.2f} ms per frame; lvgl.pyi ({} KB) shown in {:.0f} ms\n",
                   "Code editor, 5000 lines", scroll, type, base::readFile(B2OP_STUBS "/lvgl.pyi").value_or("").size() / 1024,
                   load);
        slow |= scroll > 40 || type > 40;
    }
    if (check && slow)
    {
        fmt::print("Slower than expected\n");
        return 1;
    }
    return 0;
}
