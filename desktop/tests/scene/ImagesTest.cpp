// Image files of scenes: upload, a widget's new size, crops (ports of src/ui/scene/imageUpload.ts).

#include "scene/Codegen.h"
#include "scene/Images.h"

#include "base/Sha256.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::scene;
using base::Json;

namespace
{

std::string pictureOf(int w, int h)
{
    imaging::Image image{w, h, std::vector<std::uint8_t>(static_cast<std::size_t>(w) * h * 4, 200)};
    return imaging::encodePng(image);
}

std::pair<int, int> sizeOf(const std::string& png)
{
    const auto image = imaging::decode(png);
    return {image->width, image->height};
}

project::Project withScene(const std::string& path, const SceneDoc& doc)
{
    project::Project p;
    p.files.push_back({path, withSceneHeader(doc, sceneToPython(doc, moduleOfPath(path))), false});
    return p;
}

SceneDoc sceneOf(const project::Project& p, const std::string& path)
{
    return *splitSceneHeader(p.file(path)->content).doc;
}

} // namespace

TEST_CASE("an uploaded picture keeps its original and fits the screen")
{
    project::Project p = withScene("ui/menu.py", emptyScene());
    NewOriginals added;
    const std::string photo = pictureOf(640, 256);
    const auto image = addSceneImage(p, "ui/menu.py", "My Photo!.JPG", photo, added);
    REQUIRE(image);
    CHECK(image->path == "ui/images/my_photo.png");
    CHECK(image->src == "images/my_photo.png");
    CHECK(std::pair{image->w, image->h} == std::pair{160, 64});
    CHECK(sizeOf(p.file(image->path)->content) == std::pair{160, 64});
    const std::string hash = base::sha256Hex(photo);
    CHECK(added.at(hash) == photo);
    CHECK(p.sources[image->path] == Json{{"hash", hash}, {"type", "image/png"}, {"size", photo.size()}, {"width", 640}, {"height", 256}});
    // The same picture again: the same file.
    const auto again = addSceneImage(p, "ui/menu.py", "other.png", photo, added);
    CHECK(again->path == image->path);
    CHECK_FALSE(addSceneImage(p, "ui/menu.py", "x.png", "not a picture", added).has_value());
}

TEST_CASE("a widget's new size makes its picture again, a copy when others share it")
{
    SceneDoc doc = emptyScene();
    project::Project p = withScene("menu.py", doc);
    NewOriginals added;
    const auto image = addSceneImage(p, "menu.py", "logo.png", pictureOf(100, 100), added);
    REQUIRE(image);
    for (const char* uid : {"a", "b"})
    {
        SceneWidget w = makeWidget("image", 0, 0, doc);
        w.json.update({{"uid", uid}, {"src", image->src}, {"w", 100}, {"h", 100}});
        doc.widgets.push_back(w);
    }
    p.file("menu.py")->content = withSceneHeader(doc, sceneToPython(doc, "menu"));
    const Originals originals = [&](const std::string& hash) -> std::optional<std::string> {
        const auto it = added.find(hash);
        return it == added.end() ? std::nullopt : std::optional(it->second);
    };
    // Both at 100 × 100: a's new size goes into a copy of its own.
    doc.find("a")->json.update({{"w", 50}, {"h", 40}});
    p.file("menu.py")->content = withSceneHeader(doc, sceneToPython(doc, "menu"));
    REQUIRE(fitSceneImage(p, "menu.py", "a", originals, added));
    CHECK(sceneOf(p, "menu.py").find("a")->text("src") == "images/logo_50x40.png");
    CHECK(sizeOf(p.file("images/logo_50x40.png")->content) == std::pair{50, 40});
    CHECK(sizeOf(p.file("images/logo.png")->content) == std::pair{100, 100});
    // b alone with the file: the file itself changes.
    doc = sceneOf(p, "menu.py");
    doc.find("b")->json.update({{"w", 30}, {"h", 30}});
    p.file("menu.py")->content = withSceneHeader(doc, sceneToPython(doc, "menu"));
    REQUIRE(fitSceneImage(p, "menu.py", "b", originals, added));
    CHECK(sizeOf(p.file("images/logo.png")->content) == std::pair{30, 30});
}

TEST_CASE("a crop is made from the original, and the widgets showing it take its size")
{
    SceneDoc doc = emptyScene();
    project::Project p = withScene("menu.py", doc);
    NewOriginals added;
    const auto image = addSceneImage(p, "menu.py", "wide.png", pictureOf(400, 100), added);
    SceneWidget w = makeWidget("image", 0, 0, doc);
    w.json.update({{"uid", "a"}, {"src", image->src}, {"w", image->w}, {"h", image->h}});
    doc.widgets.push_back(w);
    p.file("menu.py")->content = withSceneHeader(doc, sceneToPython(doc, "menu"));
    const Originals originals = [&](const std::string& hash) -> std::optional<std::string> { return added.at(hash); };

    REQUIRE(cropImageFile(p, image->path, imaging::Crop{100, 0, 100, 100}, std::nullopt, imaging::Scaling::Sharp, originals, added));
    CHECK(p.sources[image->path]["crop"] == Json{{"x", 100}, {"y", 0}, {"w", 100}, {"h", 100}});
    CHECK(sizeOf(p.file(image->path)->content) == std::pair{100, 100});
    CHECK(sceneOf(p, "menu.py").find("a")->w() == 100);
    // A size of one's own, then back to the whole original.
    REQUIRE(cropImageFile(p, image->path, imaging::Crop{100, 0, 100, 100}, std::pair{20, 20}, imaging::Scaling::Smooth, originals, added));
    CHECK(sizeOf(p.file(image->path)->content) == std::pair{20, 20});
    REQUIRE(cropImageFile(p, image->path, std::nullopt, std::nullopt, imaging::Scaling::Smooth, originals, added));
    CHECK_FALSE(p.sources[image->path].contains("crop"));
    CHECK(sizeOf(p.file(image->path)->content) == std::pair{160, 40});
    CHECK(sceneOf(p, "menu.py").find("a")->h() == 40);
}
