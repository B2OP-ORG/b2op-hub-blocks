// Draws the pictures of the guides (src/docs/pictures/ of the repository; those of blocks are for
// the web app, this program draws blocks live with the same code) from the sources beside
// them: blocks from Python, the hub's screen from scenes, and this program itself. The web app's
// own pictures come from scripts/guide-pictures.mjs, which also starts this.
//
//   b2op_guide_pictures            writes those that changed
//   b2op_guide_pictures --check    fails when one is out of date

#include "MainUiHarness.h"
#include "base/Files.h"
#include "base/Process.h"
#include "base/Strings.h"
#include "device/MockHub.h"
#include "docs/BlockPicture.h"
#include "editor/LanguageUi.h"
#include "i18n/Translations.h"
#include "imaging/Imaging.h"
#include "lsp/Stubs.h"
#include "preview/LvglStage.h"
#include "project/Workbench.h"
#include "projects/ProjectUi.h"
#include "scene/Codegen.h"
#include "scene/Model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

using namespace b2op;
namespace fs = std::filesystem;
using imaging::Image;

namespace
{

const fs::path kPictures = B2OP_PICTURES;
const std::vector<std::string> kLanguages{"en", "hu"};

[[noreturn]] void fail(const std::string& text)
{
    std::fprintf(stderr, "%s\n", text.c_str());
    std::exit(1);
}

std::string read(const fs::path& file)
{
    base::Result<std::string> text = base::readFile(file);
    if (!text)
        fail("Cannot read " + base::pathToUtf8(file));
    return *text;
}

/// The sources of one kind, by name.
std::vector<std::pair<std::string, std::string>> sources(const char* kind)
{
    std::vector<std::pair<std::string, std::string>> all;
    for (const fs::directory_entry& entry : fs::directory_iterator(kPictures / "sources" / kind))
        all.emplace_back(base::pathToUtf8(entry.path().stem()), read(entry.path()));
    std::ranges::sort(all);
    return all;
}

/// Writes or compares pictures and remembers what was wrong.
class Output
{
  public:
    explicit Output(bool check) : m_check(check) {}

    void picture(const std::string& name, const Image& image)
    {
        const fs::path file = kPictures / (name + ".png");
        m_seen.insert(file);
        // The same but for rounding: left alone, or every run would change the files.
        const base::Result<std::string> before = base::readFile(file);
        const base::Result<Image> old = before ? imaging::decode(*before) : base::Result<Image>(base::fail("", ""));
        if (old && isSame(*old, image))
            return;
        std::printf("%s %s\n", m_check ? "out of date:" : "written:", name.c_str());
        ++m_changed;
        if (!m_check && !base::writeFile(file, imaging::encodePng(image)))
            fail("Cannot write " + base::pathToUtf8(file));
    }

    /// Pictures without a source; those of the web app are not ours.
    void removeOthers()
    {
        for (const char* folder : {"blocks", "screens", "app"})
        {
            for (const fs::directory_entry& entry : fs::directory_iterator(kPictures / folder))
            {
                const std::string name = base::pathToUtf8(entry.path().filename());
                if (m_seen.contains(entry.path()) || name.contains(".web."))
                    continue;
                std::printf("%s %s/%s\n", m_check ? "not needed:" : "removed:", folder, name.c_str());
                ++m_changed;
                if (!m_check)
                    fs::remove(entry.path());
            }
        }
    }
    int changed() const { return m_changed; }

  private:
    static bool isSame(const Image& a, const Image& b)
    {
        if (a.width != b.width || a.height != b.height)
            return false;
        std::size_t different = 0;
        for (std::size_t i = 0; i < a.rgba.size(); i += 4)
        {
            bool same = true;
            // The colour of what cannot be seen does not matter.
            for (std::size_t c = 0; c < 4; ++c)
                same = same && std::abs(a.rgba[i + c] * (c < 3 ? a.rgba[i + 3] : 255) - b.rgba[i + c] * (c < 3 ? b.rgba[i + 3] : 255)) <= 6 * 255;
            different += same ? 0 : 1;
        }
        return different <= a.rgba.size() / 4 / 1000;
    }

    bool m_check;
    int m_changed = 0;
    std::set<fs::path> m_seen;
};

Image opaque(const test::Picture& picture)
{
    Image image{picture.width, picture.height, {}};
    for (const std::uint32_t p : picture.pixels)
        image.rgba.insert(image.rgba.end(), {static_cast<std::uint8_t>(p >> 16), static_cast<std::uint8_t>(p >> 8), static_cast<std::uint8_t>(p), 255});
    return image;
}

/// The same drawn on black and on white: what differs shines through.
Image transparent(const test::Picture& black, const test::Picture& white)
{
    Image image{black.width, black.height, std::vector<std::uint8_t>(black.pixels.size() * 4)};
    for (std::size_t i = 0; i < black.pixels.size(); ++i)
    {
        const auto channel = [&](const test::Picture& p, int shift) { return static_cast<int>((p.pixels[i] >> shift) & 0xFF); };
        int through = 0;
        for (const int shift : {16, 8, 0})
            through += channel(white, shift) - channel(black, shift);
        const int alpha = std::clamp(255 - through / 3, 0, 255);
        for (int c = 0; c < 3; ++c)
            image.rgba[i * 4 + static_cast<std::size_t>(c)] =
                alpha == 0 ? 0 : static_cast<std::uint8_t>(std::min(255, channel(black, 16 - 8 * c) * 255 / alpha));
        image.rgba[i * 4 + 3] = static_cast<std::uint8_t>(alpha);
    }
    return image;
}

void drawBlocks(Output& output)
{
    constexpr float kDensity = 2;
    // The web app shows them at 75 %.
    constexpr float kScale = 0.75f * kDensity;
    test::UiHarness ui({200, 100}, kDensity, false);
    ui::BlockPictures pictures(kPictures / "sources");
    for (const std::string& language : kLanguages)
    {
        i18n::translations().setLanguage(language);
        for (const auto& [name, python] : sources("blocks"))
        {
            const std::shared_ptr<ui::BlockPicture> picture = pictures.find("blocks/" + name, language);
            if (!picture)
                fail("blocks/" + name + ".py cannot be drawn, see above");
            ui.resize({std::ceil(picture->size().x * kScale), std::ceil(picture->size().y * kScale)});
            ImU32 background = 0;
            ui.content = [&] {
                const ImRect all({0, 0}, ImGui::GetIO().DisplaySize);
                ImDrawList& draw = *ImGui::GetBackgroundDrawList();
                draw.AddRectFilled(all.Min, all.Max, background);
                picture->draw(draw, {0, 0}, kScale, all, false);
            };
            background = IM_COL32_BLACK;
            const test::Picture black = ui.picture();
            background = IM_COL32_WHITE;
            output.picture("blocks/" + name + "." + language, transparent(black, ui.picture()));
            ui.content = {};
        }
    }
}

void drawScreens(Output& output)
{
    for (const auto& [name, json] : sources("screens"))
    {
        preview::LvglStage stage;
        stage.build(scene::parseScene(json).value());
        const preview::Frame& frame = stage.frame();
        // A bezel, so that a black screen can be seen on a dark page. Two units a pixel.
        constexpr int kPixel = 4;
        constexpr int kBezel = 12;
        const int width = frame.width * kPixel + 2 * kBezel;
        const int height = frame.height * kPixel + 2 * kBezel;
        Image image{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const int sx = x - kBezel;
                const int sy = y - kBezel;
                const bool inside = sx >= 0 && sy >= 0 && sx < frame.width * kPixel && sy < frame.height * kPixel;
                const std::uint32_t colour = inside ? frame.argb(sx / kPixel, sy / kPixel) : 0xFF3A3F47;
                std::uint8_t* p = &image.rgba[(static_cast<std::size_t>(y) * width + x) * 4];
                p[0] = static_cast<std::uint8_t>(colour >> 16);
                p[1] = static_cast<std::uint8_t>(colour >> 8);
                p[2] = static_cast<std::uint8_t>(colour);
                p[3] = 255;
            }
        }
        output.picture("screens/" + name, image);
    }
}

void drawProgram(Output& output, const fs::path& ty, const std::string& language, bool dark)
{
    // As wide as a page, so that its text is as large there as in the program itself. The density is
    // that of docs::findPicture(): sharp on every display, also enlarged.
    constexpr float kDensity = 3;
    const std::string look = ".desktop." + language + (dark ? ".dark" : ".light");
    const test::TemporaryDirectory cache;
    test::MainUiHarness h({820 * kDensity, 620 * kDensity}, kDensity, false, [&]() -> base::Result<lsp::LanguageService::Setup> {
        base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(*base::locatePaths().value().resources / "stubs", cache.path());
        if (!stubs)
            return base::fail(stubs.error());
        return lsp::LanguageService::Setup{{ty, {"server"}, {}}, *stubs, ""};
    });
    h.settings.settings().set(settings::kDarkMode, dark);
    h.settings.settings().set(settings::kLanguage, language);
    h.ui.frames(3);
    device::MockHub::Options options;
    options.name = "Rex";
    options.files = {{"/sd/main.py", ""}};
    const auto hub = std::make_shared<device::MockHub>(std::move(options));
    h.world->plug("/dev/ttyACM0", hub);
    if (!h.waitFor([&] { return h.devices.found().size() == 1; }))
        fail("No hub");
    h.devices.connect(h.devices.found()[0]);
    h.waitFor([&] { return h.devices.active() != nullptr && !h.main.runner().runnable().empty(); });

    project::Workbench& bench = h.main.workbench();
    const fs::path folder = bench.createProject(bench.defaultWorkspace(), "Robot", project::FileMode::Python).value();
    (void)base::writeFile(folder / "main.py", read(kPictures / "sources" / "app" / "main.py"));
    (void)base::writeFile(folder / "controller.remote", read(kPictures / "sources" / "app" / "controller.remote"));
    const scene::SceneDoc menu = scene::parseScene(read(kPictures / "sources" / "screens" / "menu.json")).value();
    (void)base::writeFile(folder / "menu.py", scene::withSceneHeader(menu, ""));
    int id = 0;
    h.main.projects().openFolder(folder, [&](int opened) { id = opened; });
    if (!h.waitFor([&] { return id != 0; }))
        fail("The project does not open");
    h.main.panels().show("explorer");
    h.main.projects().openFile(id, "main.py");
    if (!h.waitFor([&] { return h.main.language().service().status() == lsp::LanguageService::Status::Ready; }))
        fail("The language server does not start");
    h.ui.frames(5);
    h.main.runner().runFile(id, "main.py");
    h.waitFor([&] { return std::ranges::any_of(h.devices.console().lines(), [](const device::ConsoleLine& l) { return l.text.contains("Done!"); }); });
    if (hub->isRunning())
        hub->programEnds();
    if (!h.waitFor([&] { return !hub->isRunning() && !h.devices.active()->isRunning(); }))
        fail("The program does not end");
    const auto shoot = [&](const char* name) {
        // Messages that go by themselves would hide what is below.
        h.waitFor([&] { return bench.unsaved().empty(); });
        for (int i = 0; i < 60 && !h.main.notices().empty(); ++i)
            h.ui.frames(60);
        h.ui.moveMouse({-10, -10});
        h.ui.frames(60);
        output.picture(std::string("app/") + name + look, opaque(h.ui.picture()));
    };
    // The window is small: only what the picture is about.
    for (const char* panel : {"devices", "inspector", "deviceFiles", "outline"})
        h.main.panels().setOpen(panel, false);
    shoot("run");
    for (const char* panel : {"console", "problems", "explorer", "projects", "search", "docs", "examples"})
        h.main.panels().setOpen(panel, false);
    h.main.projects().openFile(id, "menu.py");
    h.ui.frames(10);
    shoot("scene-editor");
    h.main.projects().openFile(id, "controller.remote");
    h.ui.frames(10);
    shoot("remote-controller");
}

} // namespace

int main(int argc, char** argv)
{
    const bool check = argc == 2 && std::string_view(argv[1]) == "--check";
    if (argc > 1 && !check)
    {
        std::fputs("Usage: b2op_guide_pictures [--check]\n", stderr);
        return 2;
    }
    for (const char* folder : {"blocks", "screens", "app"})
        fs::create_directories(kPictures / folder);
    Output output(check);
    drawBlocks(output);
    drawScreens(output);
    // It is in the picture: without it there would be a warning.
    const std::vector<fs::path> ty = base::findPrograms("ty", base::Environment::forExternalPrograms());
    if (ty.empty())
    {
        std::puts("The language server ty is not installed: this program's own pictures are left out.");
        return output.changed() > 0 || !check ? 1 : 0;
    }
    for (const std::string& language : kLanguages)
    {
        for (const bool dark : {false, true})
            drawProgram(output, ty.front(), language, dark);
    }
    output.removeOthers();
    if (check && output.changed() > 0)
        std::puts("Run \"npm run guide-pictures\" in the repository's root, and look at the new pictures.");
    return check && output.changed() > 0 ? 1 : 0;
}
