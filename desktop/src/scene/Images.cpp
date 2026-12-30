#include "scene/Images.h"

#include "scene/Codegen.h"

#include "base/JsValue.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Paths.h"

#include <algorithm>
#include <cctype>

namespace b2op::scene
{

namespace
{

std::string dirOf(std::string_view path)
{
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash));
}

std::string stemOf(std::string_view path)
{
    const std::size_t slash = path.rfind('/');
    std::string name(slash == std::string_view::npos ? path : path.substr(slash + 1));
    if (const std::size_t dot = name.rfind('.'); dot != std::string::npos && dot > 0)
        name.resize(dot);
    return name;
}

/// src/utils/sanitize.ts sanitizeFilename(), with "image" for nothing.
std::string sanitize(std::string_view name)
{
    std::string out;
    bool gap = false;
    for (const char c : base::trim(name))
    {
        const char l = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '_' || l == '-')
        {
            if (gap && !out.empty())
                out += '_';
            gap = false;
            out += l;
        }
        else
            gap = true;
    }
    while (!out.empty() && out.back() == '_')
        out.pop_back();
    out.erase(0, out.find_first_not_of('_') == std::string::npos ? out.size() : out.find_first_not_of('_'));
    return out.empty() ? "image" : out;
}

std::optional<std::string> bytesOf(const Json& source, const Originals& originals, const NewOriginals& added)
{
    const std::string hash = source.value("hash", "");
    if (const auto it = added.find(hash); it != added.end())
        return it->second;
    return originals ? originals(hash) : std::nullopt;
}

base::Result<std::string> renderSource(const Json& source, const std::string& bytes, int w, int h, imaging::Scaling scaling)
{
    base::Result<imaging::Image> image = imaging::decode(bytes);
    if (!image)
        return base::fail(image.error());
    return imaging::encodePng(imaging::render(*image, cropOf(source), w, h, scaling));
}

struct Showing
{
    std::string scene;
    std::string uid;
    double w;
    double h;
};

/// Image widgets (in every scene) showing project file `path`.
std::vector<Showing> widgetsShowing(const project::Project& project, const std::string& path)
{
    std::vector<Showing> out;
    for (const project::ProjectFile& f : project.files)
    {
        if (!project::isSceneFile(f))
            continue;
        const SplitScene split = splitSceneHeader(f.content);
        if (!split.doc)
            continue;
        for (const SceneWidget& w : split.doc->widgets)
            if (w.kind() == "image" && resolveSceneSrc(f.path, w.text("src")) == path)
                out.push_back({f.path, w.uid(), w.w(), w.h()});
    }
    return out;
}

/// Rewrites a scene file: `change` edits its scene.
void patchScene(project::Project& project, const std::string& scenePath, const std::function<void(SceneDoc&)>& change)
{
    project::ProjectFile* f = project.file(scenePath);
    if (!f)
        return;
    SplitScene split = splitSceneHeader(f->content);
    if (!split.doc)
        return;
    SceneDoc doc = std::move(*split.doc);
    change(doc);
    f->content = withSceneHeader(doc, sceneToPython(doc, moduleOfPath(scenePath)));
}

std::pair<int, int> sizeOf(std::string_view png)
{
    base::Result<imaging::Image> image = imaging::decode(png);
    return image ? std::pair{image->width, image->height} : std::pair{0, 0};
}

} // namespace

std::optional<Json> sourceOf(const project::Project& project, const std::string& path, NewOriginals& added)
{
    if (project.sources.is_object() && project.sources.contains(path))
    {
        const Json& s = project.sources[path];
        if (s.is_object() && s.contains("hash") && s["hash"].is_string())
            return s;
    }
    const project::ProjectFile* f = project.file(path);
    if (!f || !f->binary)
        return std::nullopt;
    base::Result<imaging::Image> image = imaging::decode(f->content);
    if (!image)
        return std::nullopt;
    const std::string hash = base::sha256Hex(f->content);
    added[hash] = f->content;
    Json source = Json::object();
    source["hash"] = hash;
    source["type"] = imaging::typeOf(f->content).empty() ? std::string(project::binaryTypeOf(path)) : imaging::typeOf(f->content);
    source["size"] = f->content.size();
    source["width"] = image->width;
    source["height"] = image->height;
    return source;
}

imaging::Crop cropOf(const Json& source)
{
    const Json crop = source.value("crop", Json());
    if (crop.is_object())
        return {crop.value("x", 0), crop.value("y", 0), crop.value("w", 1), crop.value("h", 1)};
    return {0, 0, source.value("width", 1), source.value("height", 1)};
}

base::Result<AddedImage> addSceneImage(project::Project& project, const std::string& scenePath, const std::string& fileName, const std::string& bytes,
                                      NewOriginals& added)
{
    base::Result<imaging::Image> image = imaging::decode(bytes);
    if (!image)
        return base::fail("scene.errors.notImage", image.error().detail, {{"error", i18n::tr(image.error())}});
    const std::string hash = base::sha256Hex(bytes);
    added[hash] = bytes;
    Json source = Json::object();
    source["hash"] = hash;
    source["type"] = imaging::typeOf(bytes);
    source["size"] = bytes.size();
    source["width"] = image->width;
    source["height"] = image->height;
    const auto [w, h] = imaging::fitSize(image->width, image->height, kScreenWidth, kScreenHeight);
    const std::string png = imaging::encodePng(imaging::render(*image, {0, 0, image->width, image->height}, w, h, imaging::Scaling::Smooth));
    const std::string dir = project::relJoin(dirOf(scenePath), "images");
    for (const project::ProjectFile& f : project.files)
        if (f.binary && f.path.starts_with(dir + "/") && f.content == png)
            return AddedImage{f.path, sceneSrcFor(scenePath, f.path), w, h};
    const std::string path = project::createFile(project, dir, sanitize(stemOf(fileName)) + ".png", png, std::nullopt);
    project.sources[path] = source;
    return AddedImage{path, sceneSrcFor(scenePath, path), w, h};
}

base::Result<> fitSceneImage(project::Project& project, const std::string& scenePath, const std::string& uid, const Originals& originals,
                             NewOriginals& added)
{
    const project::ProjectFile* scene = project.file(scenePath);
    const SplitScene split = scene ? splitSceneHeader(scene->content) : SplitScene{};
    const SceneWidget* w = split.doc ? split.doc->find(uid) : nullptr;
    if (!w || w->kind() != "image")
        return {};
    const std::optional<std::string> path = resolveSceneSrc(scenePath, w->text("src"));
    const project::ProjectFile* file = path ? project.file(*path) : nullptr;
    if (!file || !file->binary)
        return {};
    const int width = std::max(1, static_cast<int>(jsRound(w->w())));
    const int height = std::max(1, static_cast<int>(jsRound(w->h())));
    if (sizeOf(file->content) == std::pair{width, height})
        return {};
    const std::optional<Json> source = sourceOf(project, *path, added);
    const std::optional<std::string> bytes = source ? bytesOf(*source, originals, added) : std::nullopt;
    if (!bytes)
        return base::fail("image.originalMissing", *path);
    base::Result<std::string> png = renderSource(*source, *bytes, width, height, imaging::Scaling::Smooth);
    if (!png)
        return base::fail(png.error());

    bool shared = false;
    for (const Showing& s : widgetsShowing(project, *path))
        shared = shared || (s.uid != uid && (s.w != width || s.h != height));
    if (!shared)
    {
        project.file(*path)->content = std::move(*png);
        project.sources[*path] = *source;
        return {};
    }
    // Shared with widgets of another size: a copy of this size beside it.
    std::string copy;
    for (const project::ProjectFile& f : project.files)
        if (f.binary && dirOf(f.path) == dirOf(*path) && f.content == *png)
            copy = f.path;
    if (copy.empty())
    {
        copy = project::createFile(project, dirOf(*path), stemOf(*path) + "_" + std::to_string(width) + "x" + std::to_string(height) + ".png", *png,
                                   std::nullopt);
        project.sources[copy] = *source;
    }
    patchScene(project, scenePath, [&](SceneDoc& doc) {
        if (SceneWidget* x = doc.find(uid))
            x->json["src"] = sceneSrcFor(scenePath, copy);
    });
    return {};
}

base::Result<> cropImageFile(project::Project& project, const std::string& path, const std::optional<imaging::Crop>& crop,
                             std::optional<std::pair<int, int>> size, imaging::Scaling scaling, const Originals& originals, NewOriginals& added)
{
    const std::optional<Json> base = sourceOf(project, path, added);
    if (!base)
        return base::fail("image.dataMissing", path);
    Json source = *base;
    const int sw = source.value("width", 1);
    const int sh = source.value("height", 1);
    if (crop && !(crop->x == 0 && crop->y == 0 && crop->w == sw && crop->h == sh))
        source["crop"] = {{"x", crop->x}, {"y", crop->y}, {"w", crop->w}, {"h", crop->h}};
    else
        source.erase("crop");
    const imaging::Crop c = cropOf(source);
    const auto [w, h] = size ? *size : imaging::fitSize(c.w, c.h, kScreenWidth, kScreenHeight);
    const std::optional<std::string> bytes = bytesOf(source, originals, added);
    if (!bytes)
        return base::fail("image.originalMissing", path);
    base::Result<std::string> png = renderSource(source, *bytes, w, h, scaling);
    if (!png)
        return base::fail(png.error());
    project.file(path)->content = std::move(*png);
    project.sources[path] = source;
    std::map<std::string, std::vector<std::string>> users;
    for (const Showing& s : widgetsShowing(project, path))
        users[s.scene].push_back(s.uid);
    for (const auto& [scenePath, uids] : users)
        patchScene(project, scenePath, [&](SceneDoc& doc) {
            for (const std::string& uid : uids)
                if (SceneWidget* x = doc.find(uid))
                {
                    x->json["w"] = w;
                    x->json["h"] = h;
                }
        });
    return {};
}

} // namespace b2op::scene
