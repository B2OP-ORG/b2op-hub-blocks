#include "programs/Programs.h"
#include "base/Strings.h"

#include "blocks/AutoShadow.h"
#include "blocks/Serialize.h"
#include "project/Paths.h"

#include "base/Json.h"

#include <algorithm>
#include <regex>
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

// ── Renaming scenes and their widgets ─────────────────────────────────────────────────────

namespace
{

std::string escapeRegex(std::string_view text)
{
    std::string out;
    for (const char c : text)
    {
        if (std::string_view("\\^$.|?*+()[]{}").find(c) != std::string_view::npos)
            out += '\\';
        out += c;
    }
    return out;
}

/// `"SCENE":"<module>"` and `"WIDGET":"<module>.<name>"` in a header (JSON.stringify writes no
/// spaces); `widget`: only that widget's fields.
std::regex fieldPattern(std::string_view module, std::optional<std::string_view> widget)
{
    const std::string m = escapeRegex(module);
    if (widget)
        return std::regex("\"WIDGET\":\"" + m + "\\." + escapeRegex(*widget) + "\"");
    return std::regex("\"SCENE\":\"" + m + "\"|\"WIDGET\":\"" + m + "\\.[^\"]*\"");
}

/// Lines of Python naming the scene (`import menu`, `menu.`) or its widget (`menu.title`,
/// `menu.title_label`, `"title"` on a line using the scene).
std::regex linePattern(std::string_view module, std::optional<std::string_view> widget)
{
    const std::string m = "(^|[^\\w.])" + escapeRegex(module);
    if (widget)
    {
        const std::string w = escapeRegex(*widget);
        return std::regex(m + "\\." + w + "(\\b|_)|" + m + "\\..*[\"']" + w + "[\"']");
    }
    return std::regex(m + "(\\.|\\s*$|\\s*,|\\s+as\\b)");
}

} // namespace

std::vector<SceneUse> findSceneUses(const project::Project& project, std::string_view module, std::optional<std::string_view> widget,
                                    std::string_view exceptPath)
{
    std::vector<SceneUse> out;
    const std::regex fields = fieldPattern(module, widget);
    const std::regex lines = linePattern(module, widget);
    for (const project::ProjectFile& file : project.files)
    {
        if (file.binary || file.path == exceptPath || !file.path.ends_with(".py") || project::isSceneFile(file))
            continue;
        const project::SplitContent split = project::splitBlocksHeader(file.content);
        if (!split.header.empty())
        {
            const std::string header(split.header);
            const auto count = std::distance(std::sregex_iterator(header.begin(), header.end(), fields), std::sregex_iterator());
            if (count > 0)
                out.push_back({file.path, true, static_cast<int>(count), {}});
            continue;
        }
        SceneUse use{file.path, false, 0, {}};
        int number = 0;
        for (const std::string_view line : base::splitLines(file.content))
        {
            ++number;
            const std::string text(line);
            if (std::regex_search(text, lines))
                use.lines.emplace_back(number, std::string(base::trim(text)));
        }
        use.count = static_cast<int>(use.lines.size());
        if (use.count > 0)
            out.push_back(std::move(use));
    }
    return out;
}

std::string renameSceneRefs(std::string_view content, std::string_view oldModule, std::optional<std::string_view> oldWidget, std::string_view newModule,
                            std::optional<std::string_view> newWidget)
{
    const project::SplitContent split = project::splitBlocksHeader(content);
    if (split.header.empty())
        return std::string(content);
    const std::string header(split.header);
    const std::regex fields = fieldPattern(oldModule, oldWidget);
    std::string renamed;
    std::size_t last = 0;
    for (auto it = std::sregex_iterator(header.begin(), header.end(), fields); it != std::sregex_iterator(); ++it)
    {
        const std::smatch& m = *it;
        renamed += header.substr(last, static_cast<std::size_t>(m.position()) - last);
        const std::string found = m.str();
        if (oldWidget)
            renamed += "\"WIDGET\":\"" + std::string(newModule) + "." + std::string(*newWidget) + "\"";
        else if (found.starts_with("\"SCENE\""))
            renamed += "\"SCENE\":\"" + std::string(newModule) + "\"";
        else
        {
            // "WIDGET":"<old>.<name>"
            const std::size_t start = std::string("\"WIDGET\":\"").size() + oldModule.size();
            renamed += "\"WIDGET\":\"" + std::string(newModule) + found.substr(start);
        }
        last = static_cast<std::size_t>(m.position() + m.length());
    }
    renamed += header.substr(last);
    const std::size_t headerStart = static_cast<std::size_t>(split.header.data() - content.data());
    return std::string(content.substr(0, headerStart)) + renamed + std::string(content.substr(headerStart + split.header.size()));
}

} // namespace b2op::programs
