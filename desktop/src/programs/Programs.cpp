#include "programs/Programs.h"

#include "blocks/AutoShadow.h"
#include "blocks/Serialize.h"
#include "project/Paths.h"

#include "base/Json.h"

#include <algorithm>
#include <set>

namespace b2op::programs
{

namespace
{

using base::Json;

/// SceneKind (src/scene/model.ts KIND_LABEL keys).
const std::set<std::string, std::less<>>& sceneKinds()
{
    static const std::set<std::string, std::less<>> kinds = {
        "label",  "panel",  "line",     "bar",    "arc",      "led",      "spinner",   "image",   "qrcode",
        "chart",  "scale",  "table",    "textarea", "rect",   "ellipse",  "arcline",   "button",  "list",
        "roller", "dropdown", "slider", "checkbox", "switch", "scrollbox", "tabview",
    };
    return kinds;
}

/// The scene file's header as parseScene() reads it; nothing when it would throw.
std::optional<blocks::SceneInfo> readScene(const project::ProjectFile& file)
{
    const project::SplitContent split = project::splitSceneHeader(file.content);
    std::string_view header = split.header;
    if (header.ends_with('\r'))
        header.remove_suffix(1);
    auto parsed = base::parseJson(header.substr(project::kSceneHeaderPrefix.size()));
    if (!parsed || !parsed->is_object())
        return std::nullopt;
    const Json& doc = *parsed;
    if (doc.value("format", Json()) != "b2op-scene" || !doc.contains("widgets") || !doc["widgets"].is_array())
        return std::nullopt;
    if (doc.contains("version") && doc["version"].is_number() && doc["version"].get<double>() > 1)
        return std::nullopt;
    blocks::SceneInfo scene{moduleOfPath(file.path), {}};
    for (const Json& w : doc["widgets"])
    {
        if (!w.is_object() || !w.contains("kind") || !w["kind"].is_string() || !sceneKinds().contains(w["kind"].get<std::string>()))
            continue;
        if (!w.contains("name") || !w["name"].is_string())
            continue;
        scene.widgets.push_back({w["name"].get<std::string>(), w["kind"].get<std::string>()});
    }
    return scene;
}

/// The remote names of one `.remote` file (parseLayout() and widgetSymbols()).
std::vector<blocks::RemoteSymbol> readLayout(const project::ProjectFile& file)
{
    std::vector<blocks::RemoteSymbol> out;
    const bool blank = std::ranges::all_of(file.content, [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
    if (blank)
        return out;
    auto parsed = base::parseJson(file.content);
    if (!parsed || !parsed->is_object())
        return out;
    const Json& layout = *parsed;
    if (layout.value("format", Json()) != "b2op-remote" || !layout.contains("widgets") || !layout["widgets"].is_array())
        return out;
    if (layout.contains("version") && layout["version"].is_number() && layout["version"].get<double>() > 1)
        return out;
    static const std::set<std::string, std::less<>> kinds = {"slider", "switch", "button", "joystick", "text_input", "display", "led", "gauge"};
    for (const Json& w : layout["widgets"])
    {
        if (!w.is_object() || !w.contains("kind") || !w["kind"].is_string() || !kinds.contains(w["kind"].get<std::string>()))
            continue;
        if (!w.contains("name") || !w["name"].is_string())
            continue;
        const std::string kind = w["kind"].get<std::string>();
        const std::string name = w["name"].get<std::string>();
        const int id = w.contains("id") && w["id"].is_number() ? w["id"].get<int>() : 0;
        // defaultsFor(): sliders hold ints, displays and gauges floats.
        const std::string defaultType = kind == "slider" ? "int" : kind == "display" || kind == "gauge" ? "float" : "";
        const std::string valueType = w.contains("valueType") && w["valueType"].is_string() ? w["valueType"].get<std::string>() : defaultType;
        const std::string role = kind == "display" || kind == "led" || kind == "gauge" ? "indicator" : "control";
        using blocks::RemoteType;
        const auto typeOf = [](const std::string& v) {
            return v == "int" ? RemoteType::Int : v == "float" ? RemoteType::Float : v == "bool" ? RemoteType::Bool : RemoteType::Str;
        };
        if (kind == "slider")
            out.push_back({name, id, valueType == "float" ? RemoteType::Float : RemoteType::Int, role});
        else if (kind == "switch" || kind == "button")
            out.push_back({name, id, RemoteType::Bool, role});
        else if (kind == "text_input")
            out.push_back({name, id, RemoteType::Str, role});
        else if (kind == "joystick")
        {
            const int idY = w.contains("idY") && w["idY"].is_number() ? w["idY"].get<int>() : id + 1;
            out.push_back({name + "_x", id, RemoteType::Int, role});
            out.push_back({name + "_y", idY, RemoteType::Int, role});
        }
        else if (kind == "display")
            out.push_back({name, id, typeOf(valueType.empty() ? "float" : valueType), role});
        else if (kind == "led")
            out.push_back({name, id, RemoteType::Bool, role});
        else if (kind == "gauge")
            out.push_back({name, id, valueType == "int" ? RemoteType::Int : RemoteType::Float, role});
    }
    return out;
}

} // namespace

std::string moduleOfPath(std::string_view path)
{
    std::string out(path);
    if (out.size() >= 3 && project::foldCase(out.substr(out.size() - 3)) == ".py")
        out.resize(out.size() - 3);
    std::ranges::replace(out, '/', '.');
    return out;
}

std::vector<blocks::SceneInfo> projectScenes(const project::Project& project)
{
    std::vector<blocks::SceneInfo> out;
    for (const project::ProjectFile& file : project.files)
        if (project::isSceneFile(file))
            if (auto scene = readScene(file))
                out.push_back(std::move(*scene));
    std::ranges::stable_sort(out, [](const blocks::SceneInfo& a, const blocks::SceneInfo& b) { return a.module < b.module; });
    return out;
}

std::vector<blocks::RemoteSymbol> projectSymbols(const project::Project& project)
{
    std::vector<blocks::RemoteSymbol> out;
    for (const project::ProjectFile& file : project.files)
        if (!file.binary && project::isRemoteFile(file.path))
            for (blocks::RemoteSymbol& s : readLayout(file))
                out.push_back(std::move(s));
    return out;
}

blocks::CodegenContext codegenContext(const project::Project& project)
{
    blocks::CodegenContext context;
    context.scenes = projectScenes(project);
    context.remotes = projectSymbols(project);
    return context;
}

std::string blocksContent(const blocks::Workspace& workspace, std::string_view python)
{
    // JSON.stringify() of the saved workspace: no spaces, UTF-8 as it is.
    const std::string json = blocks::saveWorkspace(workspace).dump(-1, ' ', false, base::Json::error_handler_t::replace);
    return std::string(project::kBlocksHeaderPrefix) + json + "\n" + std::string(python);
}

base::Result<std::string> regenerate(std::string_view content, const blocks::CodegenContext& context, std::shared_ptr<const blocks::Library> library)
{
    const project::SplitContent split = project::splitBlocksHeader(content);
    if (split.header.empty())
        return base::fail("desktop.errors.blocksDamaged", "no blocks header", {{"error", "no blocks header"}});
    auto state = base::parseJson(split.header.substr(project::kBlocksHeaderPrefix.size()));
    if (!state)
        return base::fail(state.error());
    blocks::Workspace workspace(std::move(library));
    const auto remoteKind = [&](const std::string& name) -> std::string {
        for (const blocks::RemoteSymbol& s : context.remotes)
            if (s.role == "control" && s.name == name)
                return s.type == blocks::RemoteType::Bool ? "bool" : s.type == blocks::RemoteType::Str ? "text" : "number";
        return {};
    };
    blocks::loadWorkspace(workspace, blocks::migrateWorkspaceState(*state, remoteKind));
    blocks::fillAllShadows(workspace);
    auto python = blocks::workspaceToPython(workspace, context);
    if (!python)
        return base::fail(python.error());
    return blocksContent(workspace, python->code);
}

} // namespace b2op::programs
