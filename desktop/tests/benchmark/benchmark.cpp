// Measures the software renderer with whole frames at 1920×1080.
//
//   b2op_benchmark           prints the times
//   b2op_benchmark --check   fails when a frame takes clearly longer than it should (CTest,
//                            release builds only)

#include "UiHarness.h"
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
    if (check && slow)
    {
        fmt::print("Slower than expected\n");
        return 1;
    }
    return 0;
}
