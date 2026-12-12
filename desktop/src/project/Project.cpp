#include "project/Project.h"

#include "base/BuildInfo.h"
#include "project/ErrorKeys.h"
#include "project/Paths.h"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <random>
#include <set>
#include <utility>

namespace b2op::project
{

using base::Json;

namespace
{

constexpr std::string_view modeName(FileMode mode)
{
    return mode == FileMode::Blocks ? "blocks" : "python";
}

std::string lowerExtension(std::string_view name)
{
    const std::string base = relBaseName(name);
    const std::size_t dot = base.rfind('.');
    if (dot == std::string::npos || dot == 0)
        return {};
    return foldCase(base.substr(dot + 1));
}

} // namespace

// ── Project ──────────────────────────────────────────────────────────────────────────────

const ProjectFile* Project::file(std::string_view path) const
{
    const auto found = std::ranges::find(files, path, &ProjectFile::path);
    return found == files.end() ? nullptr : &*found;
}

ProjectFile* Project::file(std::string_view path)
{
    const auto found = std::ranges::find(files, path, &ProjectFile::path);
    return found == files.end() ? nullptr : &*found;
}

bool Project::pathTaken(std::string_view path, std::string_view except) const
{
    const std::string folded = foldCase(path);
    const std::string exceptFolded = foldCase(except);
    const auto same = [&](const std::string& other) {
        const std::string candidate = foldCase(other);
        return candidate == folded && (except.empty() || candidate != exceptFolded);
    };
    return std::ranges::any_of(files, [&](const ProjectFile& f) { return same(f.path); }) ||
           std::ranges::any_of(folders, same);
}

std::optional<FileMode> Project::explicitMode(std::string_view path) const
{
    const auto found = modes.find(std::string(path));
    if (found == modes.end() || !found->is_string())
        return std::nullopt;
    if (*found == "blocks")
        return FileMode::Blocks;
    if (*found == "python")
        return FileMode::Python;
    return std::nullopt;
}

FileMode Project::mode(const ProjectFile& f) const
{
    if (const std::optional<FileMode> chosen = explicitMode(f.path))
        return *chosen;
    return !f.binary && !splitBlocksHeader(f.content).header.empty() ? FileMode::Blocks : FileMode::Python;
}

void Project::setMode(std::string_view path, std::optional<FileMode> mode)
{
    if (mode)
        modes[std::string(path)] = modeName(*mode);
    else
        modes.erase(std::string(path));
}

bool Project::liveMode() const
{
    const auto found = settings.find("liveMode");
    return found != settings.end() && found->is_boolean() && found->get<bool>();
}

std::string Project::board() const
{
    const auto found = settings.find("board");
    return found != settings.end() && found->is_string() ? found->get<std::string>() : std::string();
}

void Project::setBoard(const std::string& board)
{
    if (board.empty())
        settings.erase("board");
    else
        settings["board"] = board;
}

std::map<std::string, std::string> Project::fileBoards() const
{
    std::map<std::string, std::string> result;
    const auto found = settings.find("fileBoards");
    if (found == settings.end() || !found->is_object())
        return result;
    for (const auto& [path, board] : found->items())
    {
        if (board.is_string())
            result[path] = board.get<std::string>();
    }
    return result;
}

void Project::setFileBoard(const std::string& path, const std::string& board)
{
    Json boards = settings.contains("fileBoards") && settings["fileBoards"].is_object() ? settings["fileBoards"]
                                                                                         : Json::object();
    if (board.empty())
        boards.erase(path);
    else
        boards[path] = board;
    if (boards.empty())
        settings.erase("fileBoards");
    else
        settings["fileBoards"] = std::move(boards);
}

const HubBinding* Project::binding(std::string_view chipId) const
{
    if (chipId.empty())
        return nullptr;
    const auto found = std::ranges::find(hubs, chipId, &HubBinding::chipId);
    return found == hubs.end() ? nullptr : &*found;
}

void Project::bind(const std::string& chipId, const std::optional<std::string>& entry, const std::string& name)
{
    const auto found = std::ranges::find(hubs, chipId, &HubBinding::chipId);
    if (!entry)
    {
        if (found != hubs.end())
            hubs.erase(found);
        return;
    }
    if (found == hubs.end())
    {
        hubs.push_back({chipId, *entry, name});
        return;
    }
    found->entry = *entry;
    if (!name.empty())
        found->name = name;
}

void Project::tidy()
{
    std::set<std::string> all(folders.begin(), folders.end());
    for (const std::string& folder : folders)
    {
        for (std::string& parent : ancestorDirs(folder))
            all.insert(std::move(parent));
    }
    for (const ProjectFile& f : files)
    {
        for (std::string& folder : ancestorDirs(f.path))
            all.insert(std::move(folder));
    }
    folders.assign(all.begin(), all.end());
    sort();
}

void Project::sort()
{
    std::ranges::sort(folders, jsLess);
    folders.erase(std::ranges::unique(folders).begin(), folders.end());
    std::ranges::sort(files, [](const ProjectFile& a, const ProjectFile& b) { return jsLess(a.path, b.path); });
}

std::string newId()
{
    static thread_local std::mt19937_64 random{std::random_device{}() ^
                                               static_cast<std::uint64_t>(std::random_device{}()) << 32};
    std::array<std::uint8_t, 16> bytes{};
    for (std::size_t i = 0; i < bytes.size(); i += 8)
    {
        const std::uint64_t value = random();
        for (std::size_t j = 0; j < 8; ++j)
            bytes[i + j] = static_cast<std::uint8_t>(value >> (j * 8));
    }
    bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3f) | 0x80);
    std::string hex;
    for (const std::uint8_t byte : bytes)
        hex += fmt::format("{:02x}", byte);
    return fmt::format("{}-{}-{}-{}-{}", hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4),
                       hex.substr(20));
}

Project newProject(const std::string& title, FileMode kind)
{
    Project project;
    project.id = newId();
    project.title = title;
    project.version = std::string(base::appVersion());
    project.files.push_back({"main.py", kind == FileMode::Blocks ? newBlocksContent() : std::string()});
    project.setMode("main.py", kind);
    return project;
}

// ── Content ──────────────────────────────────────────────────────────────────────────────

namespace
{

SplitContent splitHeader(std::string_view content, std::string_view prefix, bool needsJson)
{
    if (!content.starts_with(prefix))
        return {{}, content};
    const std::size_t newline = content.find('\n');
    std::string_view header = newline == std::string_view::npos ? content : content.substr(0, newline);
    const std::string_view body = newline == std::string_view::npos ? std::string_view() : content.substr(newline + 1);
    if (header.ends_with('\r'))
        header.remove_suffix(1);
    if (needsJson && !Json::accept(header.substr(prefix.size())))
        return {{}, content};
    return {header, body};
}

} // namespace

SplitContent splitBlocksHeader(std::string_view content)
{
    return splitHeader(content, kBlocksHeaderPrefix, true);
}

SplitContent splitSceneHeader(std::string_view content)
{
    return splitHeader(content, kSceneHeaderPrefix, false);
}

std::string newBlocksContent()
{
    // newBlocksProject().workspace of the web app, as JSON.stringify writes it.
    return std::string(kBlocksHeaderPrefix) +
           R"({"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","x":40,"y":40},)"
           R"({"type":"program_forever","x":40,"y":160}]}})" +
           "\n";
}

bool isSceneFile(const ProjectFile& file)
{
    return !file.binary && lowerExtension(file.path) == "py" && file.content.starts_with(kSceneHeaderPrefix);
}

bool isRemoteFile(std::string_view name)
{
    return foldCase(name).ends_with(".remote");
}

std::string_view binaryTypeOf(std::string_view name)
{
    // Like /\.([a-z0-9]+)$/i: also a name that is only an extension.
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || name.find('/', dot) != std::string_view::npos)
        return {};
    const std::string extension = foldCase(name.substr(dot + 1));
    static constexpr std::pair<std::string_view, std::string_view> kTypes[] = {
        {"png", "image/png"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"},
        {"gif", "image/gif"}, {"bmp", "image/bmp"},  {"webp", "image/webp"},
    };
    for (const auto& [ext, type] : kTypes)
    {
        if (ext == extension)
            return type;
    }
    return {};
}

// ── Kinds ────────────────────────────────────────────────────────────────────────────────

FileKind fileKindByName(std::string_view name)
{
    if (isRemoteFile(name))
        return FileKind::Remote;
    const std::string extension = lowerExtension(name);
    if (extension.empty())
        return FileKind::File;
    struct Group
    {
        FileKind kind;
        std::initializer_list<std::string_view> extensions;
    };
    static const Group kGroups[] = {
        {FileKind::Python, {"py", "pyi"}},
        {FileKind::Mpy, {"mpy"}},
        {FileKind::Image, {"png", "jpg", "jpeg", "gif", "bmp", "webp", "svg", "ico", "tga", "ppm", "pgm", "pbm"}},
        {FileKind::Json, {"json", "jsonc", "json5"}},
        {FileKind::Text, {"txt", "md", "markdown", "rst", "log", "rtf"}},
        {FileKind::Spreadsheet, {"csv", "tsv"}},
        {FileKind::Config, {"ini", "cfg", "conf", "config", "toml", "yaml", "yml", "env", "properties", "xml"}},
        {FileKind::Audio, {"wav", "mp3", "ogg", "flac", "aac", "m4a", "pcm", "mid", "midi"}},
        {FileKind::Video, {"mp4", "avi", "mov", "mkv", "webm", "mjpeg", "mjpg"}},
        {FileKind::Archive, {"zip", "tar", "gz", "tgz", "bz2", "xz", "7z", "rar"}},
        {FileKind::Binary, {"bin", "hex", "elf", "img", "uf2", "dat", "dfu"}},
        {FileKind::Font, {"ttf", "otf", "woff", "woff2", "bdf", "pcf", "fnt"}},
        {FileKind::Script, {"sh", "bash", "bat", "cmd", "ps1"}},
        {FileKind::Source, {"c", "h", "cpp", "hpp", "cc", "js", "mjs", "ts", "html", "htm", "css"}},
        {FileKind::Certificate, {"pem", "crt", "cer", "der", "key", "pub"}},
    };
    for (const Group& group : kGroups)
    {
        if (std::ranges::find(group.extensions, extension) != group.extensions.end())
            return group.kind;
    }
    return FileKind::File;
}

FileKind fileKindOf(const Project& project, const ProjectFile& file)
{
    if (file.binary)
        return FileKind::Image;
    if (isSceneFile(file))
        return FileKind::Scene;
    const std::string extension = lowerExtension(file.path);
    if (extension == "py" || extension == "pyi")
        return project.mode(file) == FileMode::Blocks ? FileKind::Blocks : FileKind::Python;
    return fileKindByName(file.path);
}

std::string kindLabelKey(FileKind kind)
{
    static constexpr std::string_view kNames[] = {
        "python", "blocks",  "scene",  "remote",      "image",   "file",  "folder",
        "mpy",    "json",    "text",   "spreadsheet", "config",  "audio", "video",
        "archive", "binary", "font",   "script",      "source",  "certificate",
    };
    return "files.kinds." + std::string(kNames[static_cast<std::size_t>(kind)]);
}

// ── Changes ──────────────────────────────────────────────────────────────────────────────

namespace
{

/// A layout's "files" with paths moved; the same text when nothing moved.
std::string moveLayoutFiles(const std::string& content, const std::function<std::string(const std::string&)>& move)
{
    const Json::parser_callback_t none;
    Json layout = Json::parse(content, none, false);
    if (!layout.is_object() || !layout.contains("files") || !layout["files"].is_array())
        return content;
    bool changed = false;
    for (Json& entry : layout["files"])
    {
        if (!entry.is_string())
            continue;
        std::string moved = move(entry.get<std::string>());
        if (moved != entry.get<std::string>())
        {
            entry = std::move(moved);
            changed = true;
        }
    }
    return changed ? base::formatJson(layout) : content;
}

void moveKeys(Json& object, const std::function<std::string(const std::string&)>& move)
{
    if (!object.is_object())
        return;
    Json moved = Json::object();
    for (auto& [key, value] : object.items())
        moved[move(key)] = std::move(value);
    object = std::move(moved);
}

} // namespace

void retarget(Project& project, const std::function<std::string(const std::string&)>& move)
{
    for (HubBinding& binding : project.hubs)
        binding.entry = move(binding.entry);
    for (UnassignedEntry& entry : project.unassigned)
        entry.entry = move(entry.entry);
    if (project.settings.contains("fileBoards"))
        moveKeys(project.settings["fileBoards"], move);
    moveKeys(project.modes, move);
    moveKeys(project.sources, move);
    for (ProjectFile& file : project.files)
    {
        if (!file.binary && isRemoteFile(file.path))
            file.content = moveLayoutFiles(file.content, move);
    }
}

std::string createFile(Project& project, std::string_view folder, std::string_view name, std::string content,
                       std::optional<FileMode> mode)
{
    const std::string base = normalizeRelPath(relJoin(folder, name)).value_or("untitled.py");
    const std::string path = uniqueName(base, [&](const std::string& c) { return project.pathTaken(c); });
    project.files.push_back({path, std::move(content), !binaryTypeOf(path).empty()});
    project.setMode(path, mode);
    project.tidy();
    return path;
}

Outcome createFolder(Project& project, std::string_view path)
{
    const std::optional<std::string> folder = normalizeRelPath(path);
    if (!folder)
        return Problem{errors::kFolderInvalid, std::string(path)};
    if (auto problem = checkRelPath(*folder))
        return Problem{*problem, *folder};
    if (project.pathTaken(*folder))
        return Problem{errors::kExists, *folder};
    project.folders.push_back(*folder);
    project.tidy();
    return std::nullopt;
}

Outcome renameFile(Project& project, std::string_view from, std::string_view to)
{
    ProjectFile* file = project.file(from);
    if (!file)
        return Problem{errors::kNotFound, std::string(from)};
    const std::optional<std::string> path = normalizeRelPath(to);
    if (!path)
        return Problem{errors::kNameInvalid, std::string(to)};
    if (*path == from)
        return std::nullopt;
    if (auto problem = checkRelPath(*path))
        return Problem{*problem, *path};
    if (project.pathTaken(*path, from))
        return Problem{errors::kExists, *path};
    const std::string old(from);
    file->path = *path;
    retarget(project, [&](const std::string& p) { return p == old ? *path : p; });
    project.tidy();
    return std::nullopt;
}

Outcome renameFolder(Project& project, std::string_view from, std::string_view to)
{
    const std::optional<std::string> target = normalizeRelPath(to);
    if (!target)
        return Problem{errors::kFolderInvalid, std::string(to)};
    if (*target == from)
        return std::nullopt;
    if (isWithin(*target, from))
        return Problem{errors::kIntoItself, *target};
    if (auto problem = checkRelPath(*target))
        return Problem{*problem, *target};
    // Only the case changes: the same folder for systems that ignore case.
    if (project.pathTaken(*target) && foldCase(*target) != foldCase(from))
        return Problem{errors::kExists, *target};
    const std::string old(from);
    const auto move = [&](const std::string& p) { return isWithin(p, old) ? *target + p.substr(old.size()) : p; };
    for (ProjectFile& file : project.files)
        file.path = move(file.path);
    for (std::string& folder : project.folders)
        folder = move(folder);
    project.folders.push_back(*target);
    retarget(project, move);
    project.tidy();
    return std::nullopt;
}

void deleteFile(Project& project, std::string_view path)
{
    std::erase_if(project.files, [&](const ProjectFile& f) { return f.path == path; });
    project.modes.erase(std::string(path));
    project.sources.erase(std::string(path));
}

void deleteFolder(Project& project, std::string_view path)
{
    for (const ProjectFile& file : project.files)
    {
        if (isWithin(file.path, path))
        {
            project.modes.erase(file.path);
            project.sources.erase(file.path);
        }
    }
    std::erase_if(project.files, [&](const ProjectFile& f) { return isWithin(f.path, path); });
    std::erase_if(project.folders, [&](const std::string& f) { return isWithin(f, path); });
}

std::string duplicateFile(Project& project, std::string_view path)
{
    const ProjectFile* file = project.file(path);
    if (!file)
        return {};
    const ProjectFile copy = *file;
    const std::optional<FileMode> mode = project.explicitMode(path);
    const std::string target =
        uniqueName(copy.path, [&](const std::string& c) { return project.pathTaken(c); });
    project.files.push_back({target, copy.content, copy.binary});
    project.setMode(target, mode);
    if (project.sources.contains(copy.path))
        project.sources[target] = project.sources[copy.path];
    project.tidy();
    return target;
}

std::vector<std::string> mergeFiles(Project& project, const std::vector<NewFile>& files, bool overwrite)
{
    std::vector<std::string> paths;
    for (const NewFile& input : files)
    {
        const std::optional<std::string> path = normalizeRelPath(input.path);
        if (!path)
            continue;
        const std::string folded = foldCase(*path);
        const auto existing =
            std::ranges::find_if(project.files, [&](const ProjectFile& f) { return foldCase(f.path) == folded; });
        if (existing != project.files.end() && overwrite)
        {
            existing->content = input.content;
            existing->binary = input.binary;
            project.setMode(existing->path, std::nullopt);
            project.sources.erase(existing->path);
            paths.push_back(existing->path);
            continue;
        }
        const std::string target = uniqueName(*path, [&](const std::string& c) { return project.pathTaken(c); });
        project.files.push_back({target, input.content, input.binary});
        paths.push_back(target);
    }
    project.tidy();
    return paths;
}

} // namespace b2op::project
