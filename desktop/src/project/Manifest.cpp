#include "project/Manifest.h"

#include "base/Sha256.h"
#include "base/Strings.h"
#include "project/Paths.h"

#include <algorithm>
#include <map>

namespace b2op::project
{

using base::Json;

namespace
{

/// Fields of the manifest that this version reads; the others are kept as they are.
constexpr std::string_view kKnown[] = {"format", "version",    "id",      "title",       "settings",     "modes",
                                       "folders", "targets",   "hubs",    "unassigned",  "sources",      "editorVersion"};

bool isHash(std::string_view text)
{
    return text.size() == 64 &&
           std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::vector<HubBinding> readHubs(const Json& raw)
{
    std::vector<HubBinding> hubs;
    if (!raw.is_array())
        return hubs;
    for (const Json& entry : raw)
    {
        if (!entry.is_object() || !entry.contains("chipId") || !entry["chipId"].is_string() ||
            !entry.contains("entry") || !entry["entry"].is_string())
            continue;
        const std::string chipId = entry["chipId"].get<std::string>();
        if (chipId.empty() || std::ranges::find(hubs, chipId, &HubBinding::chipId) != hubs.end())
            continue;
        HubBinding binding{chipId, entry["entry"].get<std::string>(), {}};
        if (entry.contains("name") && entry["name"].is_string())
            binding.name = entry["name"].get<std::string>();
        hubs.push_back(std::move(binding));
    }
    return hubs;
}

std::vector<UnassignedEntry> readUnassigned(const Json& raw)
{
    std::vector<UnassignedEntry> result;
    if (!raw.is_array())
        return result;
    for (const Json& entry : raw)
    {
        if (entry.is_object() && entry.contains("name") && entry["name"].is_string() && entry.contains("entry") &&
            entry["entry"].is_string())
            result.push_back({entry["name"].get<std::string>(), entry["entry"].get<std::string>()});
    }
    return result;
}

/// Roles of editors before 2.12 ("Robot 1 runs a.py"). Which hub played a role was kept in the
/// browser, so here every role waits for a hub.
void migrateRoles(Project& project, const Json& roles)
{
    std::map<std::string, std::string> entryOf;
    std::map<std::string, std::string> boards;
    for (const Json& role : roles)
    {
        if (!role.is_object() || !role.contains("id") || !role["id"].is_string() || !role.contains("role") ||
            !role["role"].is_string() || !role.contains("entry") || !role["entry"].is_string())
            continue;
        const std::string entry = role["entry"].get<std::string>();
        entryOf[role["id"].get<std::string>()] = entry;
        if (role.contains("board") && role["board"].is_string() && !role["board"].get<std::string>().empty() &&
            !entry.empty())
            boards[entry] = role["board"].get<std::string>();
        project.unassigned.push_back({role["role"].get<std::string>(), entry});
    }
    // The boards of roles first, then those the project had: { ...fileBoards, ...settings.fileBoards }
    if (!boards.empty())
    {
        Json merged = Json::object();
        for (const auto& [entry, board] : boards)
            merged[entry] = board;
        if (project.settings.contains("fileBoards") && project.settings["fileBoards"].is_object())
        {
            for (const auto& [entry, board] : project.settings["fileBoards"].items())
                merged[entry] = board;
        }
        project.settings["fileBoards"] = std::move(merged);
    }
    // Controller layouts named roles; now they name the files of those roles.
    for (ProjectFile& file : project.files)
    {
        if (file.binary || !isRemoteFile(file.path))
            continue;
        const Json::parser_callback_t none;
        Json layout = Json::parse(file.content, none, false);
        if (!layout.is_object() || !layout.contains("roles") || !layout["roles"].is_array())
            continue;
        std::vector<std::string> files;
        for (const Json& role : layout["roles"])
        {
            if (!role.is_string())
                continue;
            const auto found = entryOf.find(role.get<std::string>());
            if (found != entryOf.end() && !found->second.empty() &&
                std::ranges::find(files, found->second) == files.end())
                files.push_back(found->second);
        }
        layout.erase("roles");
        if (!files.empty())
            layout["files"] = files;
        file.content = base::formatJson(layout);
    }
}

} // namespace

bool isOriginalsPath(std::string_view path)
{
    return path == kOriginalsDir || (path.starts_with(kOriginalsDir) && path.size() > kOriginalsDir.size() &&
                                     path[kOriginalsDir.size()] == '/');
}

bool isUtf8(std::string_view bytes)
{
    std::size_t i = 0;
    while (i < bytes.size())
    {
        const auto c = static_cast<unsigned char>(bytes[i]);
        if (c < 0x80)
        {
            ++i;
            continue;
        }
        std::size_t length = 0;
        std::uint32_t code = 0;
        std::uint32_t minimum = 0;
        if (c >= 0xc2 && c <= 0xdf)
        {
            length = 2;
            code = c & 0x1fu;
            minimum = 0x80;
        }
        else if (c >= 0xe0 && c <= 0xef)
        {
            length = 3;
            code = c & 0x0fu;
            minimum = 0x800;
        }
        else if (c >= 0xf0 && c <= 0xf4)
        {
            length = 4;
            code = c & 0x07u;
            minimum = 0x10000;
        }
        else
        {
            return false;
        }
        if (i + length > bytes.size())
            return false;
        for (std::size_t j = 1; j < length; ++j)
        {
            const auto next = static_cast<unsigned char>(bytes[i + j]);
            if ((next & 0xc0u) != 0x80)
                return false;
            code = code << 6 | (next & 0x3fu);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
            return false;
        i += length;
    }
    return true;
}

Json manifestOf(const Project& project, const ManifestOptions& options)
{
    Json manifest = Json::object();
    manifest["format"] = kManifestFormat;
    manifest["version"] = kManifestVersion;
    if (options.withId)
        manifest["id"] = project.id;
    manifest["title"] = project.title;
    manifest["settings"] = project.settings;
    Json modes = Json::object();
    for (const auto& [path, mode] : project.modes.items())
    {
        const ProjectFile* file = project.file(path);
        if (file && !file->binary)
            modes[path] = mode;
    }
    manifest["modes"] = std::move(modes);
    manifest["folders"] = project.folders;
    if (!project.hubs.empty())
    {
        Json hubs = Json::array();
        for (const HubBinding& binding : project.hubs)
        {
            Json entry = {{"chipId", binding.chipId},
                          {"entry", options.hubPaths ? deviceRelPath(binding.entry) : binding.entry}};
            if (!binding.name.empty())
                entry["name"] = binding.name;
            hubs.push_back(std::move(entry));
        }
        manifest["hubs"] = std::move(hubs);
    }
    if (!project.unassigned.empty())
    {
        Json unassigned = Json::array();
        for (const UnassignedEntry& entry : project.unassigned)
            unassigned.push_back({{"name", entry.name}, {"entry", entry.entry}});
        manifest["unassigned"] = std::move(unassigned);
    }
    if (options.sources && !project.sources.empty())
    {
        Json sources = Json::object();
        for (const auto& [path, source] : project.sources.items())
        {
            if (project.file(path))
                sources[path] = source;
        }
        if (!sources.empty())
            manifest["sources"] = std::move(sources);
    }
    if (!project.version.empty())
        manifest["editorVersion"] = project.version;
    for (const auto& [key, value] : project.extra.items())
        manifest[key] = value;
    return manifest;
}

std::string manifestText(const Project& project, const ManifestOptions& options)
{
    return base::formatJson(manifestOf(project, options));
}

std::optional<Json> parseManifest(std::string_view text)
{
    const Json::parser_callback_t none;
    Json manifest = Json::parse(text, none, false);
    if (!manifest.is_object() || !manifest.contains("format") || !manifest["format"].is_string())
        return std::nullopt;
    const std::string format = manifest["format"].get<std::string>();
    if (format != kManifestFormat && format != "b2op-project-zip")
        return std::nullopt;
    return manifest;
}

Imported projectFromEntries(const Entries& entries, const std::string& fallbackTitle)
{
    Imported result;
    Project& project = result.project;
    std::optional<Json> manifest;
    if (const auto found = entries.files.find(std::string(kManifestName)); found != entries.files.end())
        manifest = parseManifest(found->second);
    result.hadManifest = manifest.has_value();
    const Json empty = Json::object();
    const Json& m = manifest ? *manifest : empty;
    const auto field = [&](const char* name) -> const Json* {
        const auto found = m.find(name);
        return found == m.end() ? nullptr : &*found;
    };
    const auto text = [&](const char* name) {
        const Json* value = field(name);
        return value && value->is_string() ? value->get<std::string>() : std::string();
    };

    std::set<std::string> available = entries.originals;
    for (const auto& [path, bytes] : entries.files)
    {
        if (!path.starts_with(std::string(kOriginalsDir) + "/"))
            continue;
        const std::string hash = path.substr(kOriginalsDir.size() + 1);
        if (isHash(hash) && base::sha256Hex(bytes) == hash)
        {
            available.insert(hash);
            result.originals[hash] = bytes;
        }
    }

    std::set<std::string> folders;
    if (const Json* list = field("folders"); list && list->is_array())
    {
        for (const Json& folder : *list)
        {
            if (folder.is_string() && !isOriginalsPath(folder.get<std::string>()))
                folders.insert(folder.get<std::string>());
        }
    }
    for (const std::string& folder : entries.folders)
    {
        if (const std::optional<std::string> normal = normalizeRelPath(folder); normal && !isOriginalsPath(*normal))
            folders.insert(*normal);
    }

    const Json* modes = field("modes");
    const Json* sources = field("sources");
    for (const auto& [name, bytes] : entries.files)
    {
        if (name == kManifestName || name.starts_with(std::string(kOriginalsDir) + "/"))
            continue;
        if (name.ends_with('/'))
        {
            if (const std::optional<std::string> folder = normalizeRelPath(name); folder && !isOriginalsPath(*folder))
                folders.insert(*folder);
            continue;
        }
        const std::optional<std::string> path = normalizeRelPath(name);
        if (!path)
            continue;
        if (!binaryTypeOf(*path).empty())
        {
            project.files.push_back({*path, bytes, true});
            if (sources && sources->is_object() && sources->contains(*path))
            {
                const Json& source = (*sources)[*path];
                if (source.is_object() && source.contains("hash") && source["hash"].is_string() &&
                    available.contains(source["hash"].get<std::string>()))
                    project.sources[*path] = source;
            }
            continue;
        }
        if (!isUtf8(bytes))
        {
            result.skipped.push_back(*path);
            continue;
        }
        project.files.push_back({*path, bytes, false});
    }
    // Modes in the order of the manifest, for files that exist.
    if (modes && modes->is_object())
    {
        for (const auto& [path, mode] : modes->items())
        {
            const ProjectFile* file = project.file(path);
            if (file && !file->binary && mode.is_string() && (mode == "blocks" || mode == "python"))
                project.modes[path] = mode;
        }
    }

    const std::string title = text("title");
    project.title = base::trim(title).empty() ? fallbackTitle : title;
    project.id = text("id");
    if (project.id.empty())
    {
        project.id = newId();
        result.newId = true;
    }
    // A zip manifest of version 1 had "3.0.0" or nothing; only editorVersion names an editor.
    project.version = text("editorVersion");
    project.settings = Json{{"liveMode", false}};
    if (const Json* settings = field("settings"); settings && settings->is_object())
    {
        for (const auto& [key, value] : settings->items())
            project.settings[key] = value;
    }
    if (const Json* hubs = field("hubs"))
        project.hubs = readHubs(*hubs);
    if (const Json* unassigned = field("unassigned"))
        project.unassigned = readUnassigned(*unassigned);
    project.folders.assign(folders.begin(), folders.end());
    for (const auto& [key, value] : m.items())
    {
        if (std::ranges::find(kKnown, key) == std::end(kKnown))
            project.extra[key] = value;
    }
    if (const Json* roles = field("targets"); roles && roles->is_array() && !roles->empty())
    {
        migrateRoles(project, *roles);
        result.migrated = true;
    }
    if (manifest && (text("format") != kManifestFormat || !field("version") || *field("version") != kManifestVersion))
        result.migrated = true;
    project.sort();
    std::ranges::sort(result.skipped, jsLess);
    return result;
}

Exported projectToEntries(const Project& project, const std::map<std::string, std::string>& originals,
                          const ManifestOptions& options)
{
    Exported result;
    Project copy = project;
    if (options.sources)
    {
        Json kept = Json::object();
        for (const auto& [path, source] : copy.sources.items())
        {
            const std::string hash = source.is_object() && source.contains("hash") && source["hash"].is_string()
                                         ? source["hash"].get<std::string>()
                                         : std::string();
            const auto bytes = originals.find(hash);
            if (bytes == originals.end() || !copy.file(path))
                continue;
            kept[path] = source;
            const std::string name = std::string(kOriginalsDir) + "/" + hash;
            if (std::ranges::find(result.files, name, &std::pair<std::string, std::string>::first) ==
                result.files.end())
                result.files.emplace_back(name, bytes->second);
        }
        copy.sources = std::move(kept);
    }
    for (const ProjectFile& file : copy.files)
        result.files.emplace_back(file.path, file.content);
    for (const std::string& folder : copy.folders)
    {
        const bool hasFiles = std::ranges::any_of(
            copy.files, [&](const ProjectFile& f) { return f.path.starts_with(folder + "/"); });
        if (!hasFiles)
            result.emptyFolders.push_back(folder);
    }
    result.files.emplace_back(std::string(kManifestName), manifestText(copy, options));
    return result;
}

} // namespace b2op::project
