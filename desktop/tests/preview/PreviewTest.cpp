// The scene preview: LVGL pictures of every widget kind, and a stage that never crashes or leaks
// whatever the scene file holds. The pictures are LVGL's own (tests/data/pictures/scene-*.qoi);
// tests/hardware compares them with what a hub shows.

#include "preview/LvglStage.h"
#include "scene/Model.h"

#include "Picture.h"

#include "base/Files.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

#include <cctype>
#include <map>

#include <stb_image.h>

using namespace b2op;
using namespace b2op::preview;
using base::Json;

namespace
{

const bool translations = [] {
    i18n::setTranslations(i18n::Translations::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
    return true;
}();

const Json& golden()
{
    static const Json cases = base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "scenes.json").value()["cases"];
    return cases;
}

/// "containers tabview" → "containers-tabview"
std::string slug(const std::string& name)
{
    std::string out;
    for (char c : name)
        out += std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '-';
    return out;
}

test::Picture picture(LvglStage& stage)
{
    const Frame& f = stage.frame();
    return {f.width, f.height, f.argb()};
}

/// A 4 × 4 red PNG.
const std::vector<std::uint8_t> kRedPng = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x00, 0x04, 0x08, 0x06, 0x00, 0x00, 0x00, 0xa9, 0xf1, 0x9e, 0x7e, 0x00, 0x00, 0x00, 0x12, 0x49,
    0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x19, 0x33, 0x90, 0x2e, 0x00, 0x00, 0x3c, 0x40,
    0x1f, 0xe1, 0xe0, 0x81, 0x77, 0xb4, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

std::optional<std::vector<std::uint8_t>> images(const std::string& src)
{
    if (src == "images/red.png")
        return kRedPng;
    return std::nullopt;
}

scene::SceneDoc parsed(const Json& c)
{
    return scene::parseScene(c["header"].get<std::string>()).value();
}

/// Pictures kept for the scenes of the golden file: every kind alone and together, containers.
bool pictured(const std::string& name)
{
    return name.starts_with("kind ") || name == "every kind" || name.starts_with("containers ");
}

} // namespace

TEST_CASE("every widget kind looks as LVGL draws it")
{
    LvglStage stage;
    int count = 0;
    for (const Json& c : golden())
    {
        const std::string name = c["name"].get<std::string>();
        if (!pictured(name))
            continue;
        CAPTURE(name);
        stage.build(parsed(c), images);
        const std::string problem = test::checkPicture("scene-" + slug(name), picture(stage), 0);
        CHECK_MESSAGE(problem.empty(), problem);
        ++count;
    }
    CHECK(count > 25);
}

TEST_CASE("the preview looks as the hub's screen")
{
    // Pictures of the same scenes, taken by a hub: b2op_hardware_check <port> scenes.
    const std::filesystem::path folder = std::filesystem::path(B2OP_TEST_DATA) / "pictures" / "scenes";
    std::map<std::string, const Json*> cases;
    for (const Json& c : golden())
        cases[slug(c["name"].get<std::string>())] = &c;
    LvglStage stage;
    int count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder))
    {
        if (entry.path().extension() != ".png")
            continue;
        const std::string name = entry.path().stem().string();
        CAPTURE(name);
        REQUIRE(cases.contains(name));
        const std::string png = base::readFile(entry.path()).value();
        int width = 0, height = 0, channels = 0;
        stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(png.data()), static_cast<int>(png.size()), &width, &height, &channels, 3);
        REQUIRE(pixels != nullptr);
        stage.build(parsed(*cases[name]), images);
        const Frame& f = stage.frame();
        REQUIRE(width == f.width);
        REQUIRE(height == f.height);
        int differ = 0;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const stbi_uc* p = pixels + (static_cast<std::size_t>(y) * width + x) * 3;
                const std::uint32_t hub = 0xFF000000u | (std::uint32_t(p[0]) << 16) | (std::uint32_t(p[1]) << 8) | p[2];
                differ += hub != f.argb(x, y);
            }
        stbi_image_free(pixels);
        // A spinner turns while the hub takes the picture; everything else is the same.
        const bool spins = name == "kind-spinner" || name == "every-kind";
        CHECK(differ <= (spins ? 120 : 0));
        ++count;
    }
    CHECK(count > 25);
}

TEST_CASE("an image shows its PNG, a missing one is reported")
{
    LvglStage stage;
    scene::SceneDoc doc = scene::emptyScene();
    scene::SceneWidget img = scene::makeWidget("image", 10, 10, doc);
    img.json.update({{"w", 40}, {"h", 20}, {"src", "images/red.png"}});
    doc.widgets.push_back(img);
    stage.build(doc, images);
    CHECK(stage.problems().empty());
    // Stretched over the whole widget (LVGL's scaling blends a little).
    const Frame& f = stage.frame();
    const auto red = [&](int x, int y) {
        const std::uint32_t c = f.argb(x, y);
        return ((c >> 16) & 0xFF) > 0xE0 && ((c >> 8) & 0xFF) < 0x20 && (c & 0xFF) < 0x20;
    };
    CHECK(red(10, 10));
    CHECK(red(48, 28));
    CHECK_FALSE(red(51, 31));

    doc.widgets[0].json["src"] = "images/missing.png";
    stage.build(doc, images);
    REQUIRE(stage.problems().size() == 1);
    CHECK(stage.problems()[0].key == "desktop.scene.problems.imageMissing");
    CHECK(stage.problems()[0].values == std::vector<std::pair<std::string, std::string>>{{"src", "images/missing.png"}});
    CHECK(stage.frame().argb(10, 10) != 0xFFFF0000u);
}

TEST_CASE("the clock moves only when asked")
{
    LvglStage stage;
    scene::SceneDoc doc = scene::emptyScene();
    doc.widgets.push_back(scene::makeWidget("spinner", 10, 10, doc));
    stage.build(doc);
    CHECK(stage.animating());
    const std::vector<std::uint16_t> before = stage.frame().pixels;
    CHECK(stage.frame().pixels == before);
    stage.advance(100);
    CHECK(stage.frame().pixels != before);

    doc.widgets[0] = scene::makeWidget("label", 10, 10, doc);
    stage.build(doc);
    CHECK_FALSE(stage.animating());
}

TEST_CASE("stages side by side keep their own scenes")
{
    scene::SceneDoc red = scene::emptyScene();
    red.bg = "#ff0000";
    scene::SceneDoc blue = scene::emptyScene();
    blue.bg = "#0000ff";
    LvglStage a;
    LvglStage b;
    a.build(red);
    b.build(blue);
    CHECK(a.frame().argb(5, 5) == 0xFFFF0000u);
    CHECK(b.frame().argb(5, 5) == 0xFF0000FFu);
    {
        LvglStage c;
        c.build(red);
    }
    a.build(blue);
    CHECK(a.frame().argb(5, 5) == 0xFF0000FFu);
    CHECK(b.frame().argb(5, 5) == 0xFF0000FFu);
}

TEST_CASE("any scene file builds without trouble")
{
    // All of the golden file: random properties, broken widgets, newer kinds. Run under the
    // sanitizers, this also finds what leaks.
    for (int round = 0; round < 2; ++round)
    {
        LvglStage stage;
        for (const Json& c : golden())
        {
            CAPTURE(c["name"].get<std::string>());
            const auto doc = scene::parseScene(c["header"].get<std::string>());
            if (!doc)
                continue;
            stage.build(*doc, images);
            stage.advance(50);
            CHECK(stage.frame().pixels.size() == static_cast<std::size_t>(scene::kScreenWidth * scene::kScreenHeight));
        }
    }
}

TEST_CASE("bad values never reach LVGL")
{
    LvglStage stage;
    scene::SceneDoc doc = scene::emptyScene();
    const Json bad[] = {nullptr, "x", -1e12, 1e12, -1, 0, true, Json::array({1}), Json::object({{"a", 1}})};
    for (const std::string& kind : scene::sceneKinds())
        for (const char* prop : {"x", "y", "w", "h", "value", "min", "max", "width", "font", "items", "icons", "cells", "points", "tab",
                                 "angle", "crop", "startAngle", "endAngle", "rotation", "ticks", "majorEvery", "pointCount", "values",
                                 "spinTime", "spinArc", "barSize", "opacity", "longMode", "align", "text", "src", "color", "bg"})
            for (const Json& v : bad)
            {
                scene::SceneWidget w = scene::makeWidget(kind, 0, 0, doc);
                w.json[prop] = v;
                doc.widgets = {w};
                stage.build(doc, images);
            }
    CHECK(stage.frame().pixels.size() == static_cast<std::size_t>(scene::kScreenWidth * scene::kScreenHeight));
}

TEST_CASE("the hub's buttons move the focus, edit and send events")
{
    LvglStage stage;
    scene::SceneDoc doc = scene::emptyScene();
    doc.widgets.push_back(scene::makeWidget("button", 4, 4, doc));
    doc.widgets.push_back(scene::makeWidget("slider", 4, 40, doc));
    doc.widgets.push_back(scene::makeWidget("list", 4, 60, doc));
    stage.build(doc);
    const auto tap = [&](LvglStage::Button b) {
        stage.press(b);
        stage.release();
        for (int i = 0; i < 4; ++i)
            stage.advance(40);
    };
    const auto events = [&] {
        std::vector<std::string> out;
        for (const LvglStage::Event& e : stage.takeEvents())
            out.push_back(e.widget + "(" + e.args + ")");
        return out;
    };
    CHECK(events().empty());
    // The first widget has the focus: centre clicks it.
    tap(LvglStage::Button::Center);
    CHECK(events() == std::vector<std::string>{"button0()"});
    // Up: the slider; centre starts editing, up and down change it, left stops.
    tap(LvglStage::Button::Up);
    tap(LvglStage::Button::Center);
    tap(LvglStage::Button::Up);
    tap(LvglStage::Button::Up);
    CHECK(events() == std::vector<std::string>{"slider0(51)", "slider0(52)"});
    tap(LvglStage::Button::Left);
    tap(LvglStage::Button::Up);
    tap(LvglStage::Button::Right);
    CHECK(events() == std::vector<std::string>{"list0(0, \"Start\")"});
}
