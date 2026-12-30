#include "run/DeviceSync.h"

#include "device/ErrorKeys.h"
#include "i18n/Translations.h"
#include "project/Folder.h"
#include "project/Paths.h"
#include "run/FirmwareFiles.h"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <set>

namespace b2op::run
{

using device::DirEntry;
using device::HubClient;
using i18n::tr;
using project::devJoin;
using project::Project;
using project::ProjectFile;

namespace
{

std::unexpected<base::Error> problem(const char* key, std::vector<std::pair<std::string, std::string>> values,
                                     std::string detail)
{
    return base::fail(key, std::move(detail), std::move(values));
}

/// Everything below `folder` that is not the firmware's: folders without firmware files as a
/// whole, folders with them looked into.
base::Result<> userEntries(HubClient& client, const std::string& folder, std::vector<std::pair<std::string, bool>>& out)
{
    base::Result<std::vector<DirEntry>> entries = client.listFolder(folder);
    if (!entries)
        return base::fail(entries.error());
    for (const DirEntry& entry : *entries)
    {
        const std::string path = devJoin(folder, entry.name);
        if (entry.isFolder && holdsFirmwareFiles(path))
        {
            if (auto inner = userEntries(client, path, out); !inner)
                return inner;
        }
        else if (entry.isFolder || !isFirmwareFile(path))
        {
            out.emplace_back(path, entry.isFolder);
        }
    }
    return {};
}

base::Result<> removeTree(HubClient& client, const std::string& path, bool isFolder, const std::stop_token& stop)
{
    if (stop.stop_requested())
        return base::fail(device::errors::kCancelled, "Cancelled");
    if (isFolder)
    {
        base::Result<std::vector<DirEntry>> entries = client.listFolder(path);
        if (!entries)
            return base::fail(entries.error());
        for (const DirEntry& entry : *entries)
        {
            if (auto removed = removeTree(client, devJoin(path, entry.name), entry.isFolder, stop); !removed)
                return removed;
        }
    }
    if (base::Result<> removed = client.remove(path); !removed)
        return problem("runs.sync.deleteFailed", {{"path", path}, {"error", tr(removed.error())}},
                       removed.error().detail);
    return {};
}

std::string text(device::ByteView bytes)
{
    return std::string(device::asText(bytes));
}

} // namespace

std::string projectRoot(const std::string& title)
{
    return "/sd/" + project::sanitizeFilename(title);
}

std::string projectRootOn(bool singleProject, const std::string& title)
{
    return singleProject ? "/" : projectRoot(title);
}

std::string devicePathOn(bool singleProject, const std::string& title, const std::string& path)
{
    return devJoin(projectRootOn(singleProject, title), project::deviceRelPath(path));
}

std::string uploadHash(const ProjectFile& file)
{
    return project::contentHash(file.content);
}

std::string hubManifest(const Project& project)
{
    return project::manifestText(project, {.sources = false, .hubPaths = true});
}

base::Result<> ensureFolders(HubClient& client, const std::vector<std::string>& folders)
{
    std::set<std::string> all;
    for (const std::string& folder : folders)
    {
        std::string path;
        for (std::size_t start = 1; start <= folder.size();)
        {
            const std::size_t slash = folder.find('/', start);
            const std::string part = folder.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
            if (!part.empty())
            {
                path += "/" + part;
                all.insert(path);
            }
            if (slash == std::string::npos)
                break;
            start = slash + 1;
        }
    }
    std::vector<std::string> sorted(all.begin(), all.end());
    std::ranges::sort(sorted, [](const std::string& a, const std::string& b) {
        const auto depth = [](const std::string& p) { return std::ranges::count(p, '/'); };
        return depth(a) != depth(b) ? depth(a) < depth(b) : a < b;
    });
    std::map<std::string, std::optional<std::map<std::string, bool>>> listings;
    std::set<std::string> exists{"/", "/sd"};
    for (const std::string& folder : sorted)
    {
        if (exists.contains(folder))
            continue;
        const std::string parent = project::devParent(folder);
        const std::string name = project::devBaseName(folder);
        if (!listings.contains(parent))
        {
            std::optional<std::map<std::string, bool>> names;
            if (base::Result<std::vector<DirEntry>> entries = client.listFolder(parent))
            {
                names.emplace();
                for (const DirEntry& entry : *entries)
                    (*names)[entry.name] = entry.isFolder;
            }
            listings[parent] = std::move(names);
        }
        const std::optional<std::map<std::string, bool>>& names = listings[parent];
        if (names && names->contains(name))
        {
            if (!names->at(name))
                return problem("runs.sync.isFile", {{"dir", folder}}, folder + " is a file");
            exists.insert(folder);
            continue;
        }
        if (!client.supports(device::Kind::Mkdir))
            return problem("runs.sync.noMkdir", {{"dir", folder}}, "no MKDIR");
        if (base::Result<> made = client.makeFolder(folder); !made)
            return problem("runs.sync.mkdirFailed", {{"dir", folder}, {"error", tr(made.error())}},
                           made.error().detail);
        exists.insert(folder);
        listings[folder] = std::map<std::string, bool>{};
    }
    return {};
}

base::Result<std::optional<RootClaim>> checkRoot(HubClient& client, const Project& project,
                                                 const std::string& deviceKey, UploadRecords& records)
{
    std::vector<std::pair<std::string, bool>> entries;
    if (auto found = userEntries(client, "/", entries); !found)
        return base::fail(found.error());
    if (entries.empty())
    {
        records.forget(project.id, deviceKey);
        return std::nullopt;
    }
    bool ours = false;
    RootClaim claim;
    const std::string manifestPath = "/" + std::string(project::kManifestName);
    if (std::ranges::any_of(entries, [&](const auto& e) { return !e.second && e.first == manifestPath; }))
    {
        if (base::Result<device::Bytes> bytes = client.readFile(manifestPath))
        {
            const std::string manifest = text(*bytes);
            const UploadRecords::Files uploaded = records.of(project.id, deviceKey);
            const auto last = uploaded.find(std::string(project::kManifestName));
            if (const std::optional<base::Json> parsed = project::parseManifest(manifest))
            {
                ours = parsed->value("id", std::string()) == project.id;
                claim.existing = parsed->value("title", std::string());
            }
            ours = ours || (last != uploaded.end() && last->second == project::contentHash(manifest));
        }
    }
    if (ours)
        return std::nullopt;
    for (const auto& [path, isFolder] : entries)
        claim.entries.push_back(path.substr(1) + (isFolder ? "/" : ""));
    std::ranges::sort(claim.entries);
    return claim;
}

base::Result<> clearRoot(HubClient& client, const std::string& deviceKey, UploadRecords& records,
                         const std::stop_token& stop, const StatusReport& report)
{
    std::vector<std::pair<std::string, bool>> entries;
    if (auto found = userEntries(client, "/", entries); !found)
        return found;
    if (report)
        report({.label = tr("runs.sync.deleting")});
    for (const auto& [path, isFolder] : entries)
    {
        if (auto removed = removeTree(client, path, isFolder, stop); !removed)
            return removed;
    }
    records.forgetDevice(deviceKey);
    return {};
}

std::vector<std::string> changedFiles(const Project& project, const UploadRecords::Files& uploaded)
{
    std::vector<std::string> result;
    for (const ProjectFile& file : project.files)
    {
        const auto known = uploaded.find(file.path);
        if (known == uploaded.end() || known->second != uploadHash(file))
            result.push_back(file.path);
    }
    return result;
}

base::Result<SyncResult> syncProject(HubClient& client, const Project& project, bool singleProject,
                                     const std::string& deviceKey, UploadRecords& records, const SyncOptions& options,
                                     const std::stop_token& stop, const StatusReport& report)
{
    std::vector<const ProjectFile*> pool;
    if (!options.manifestOnly)
    {
        for (const ProjectFile& file : project.files)
        {
            if (options.only.empty() || std::ranges::find(options.only, file.path) != options.only.end())
                pool.push_back(&file);
        }
    }
    const UploadRecords::Files uploaded = records.of(project.id, deviceKey);
    std::vector<const ProjectFile*> todo;
    for (const ProjectFile* file : pool)
    {
        const auto known = uploaded.find(file->path);
        if (options.all || known == uploaded.end() || known->second != uploadHash(*file))
            todo.push_back(file);
    }
    const std::string root = projectRootOn(singleProject, project.title);

    std::vector<std::string> folders{root};
    for (const ProjectFile* file : todo)
    {
        for (const std::string& folder : project::ancestorDirs(file->path))
            folders.push_back(devJoin(root, project::deviceRelPath(folder)));
    }
    if (options.all && options.only.empty())
    {
        for (const std::string& folder : project.folders)
            folders.push_back(devJoin(root, project::deviceRelPath(folder)));
    }
    if (auto made = ensureFolders(client, folders); !made)
        return base::fail(made.error());

    const auto upload = [&](const std::string& path, std::string_view bytes, const std::string& name, int index,
                            int count) -> base::Result<> {
        const std::string label = tr("deviceFiles.uploading", {{"name", name}});
        if (report)
            report({label, 0, bytes.size(), index, count});
        return client.writeFile(path, device::asBytes(bytes), stop, [&](std::size_t done, std::size_t total) {
            if (report)
                report({label, done, total, index, count});
        });
    };

    // The manifest goes first: "Open from hub" gets the project back as it was, and the
    // firmware reads its "hubs" to find the file it runs.
    if (options.only.empty())
    {
        const std::string manifest = hubManifest(project);
        const std::string hash = project::contentHash(manifest);
        const auto known = uploaded.find(std::string(project::kManifestName));
        if (options.all || known == uploaded.end() || known->second != hash)
        {
            if (auto sent = upload(devJoin(root, project::kManifestName), manifest,
                                   std::string(project::kManifestName), 0, 0);
                !sent)
                return base::fail(sent.error());
            records.record(project.id, deviceKey, std::string(project::kManifestName), hash);
        }
    }
    int index = 0;
    for (const ProjectFile* file : todo)
    {
        ++index;
        if (stop.stop_requested())
            return base::fail(device::errors::kCancelled, "Cancelled");
        const std::string path = devJoin(root, project::deviceRelPath(file->path));
        if (auto sent = upload(path, file->content, file->path, index, static_cast<int>(todo.size())); !sent)
            return base::fail(sent.error());
        records.record(project.id, deviceKey, file->path, uploadHash(*file));
    }
    return SyncResult{static_cast<int>(todo.size()), static_cast<int>(pool.size() - todo.size())};
}

base::Result<std::vector<HubProject>> listHubProjects(HubClient& client, bool singleProject,
                                                      const std::string& fallbackTitle)
{
    const auto projectAt = [&](const std::string& folder, const std::string& fallback) -> std::optional<HubProject> {
        base::Result<std::vector<DirEntry>> inside = client.listFolder(folder);
        if (!inside || std::ranges::none_of(*inside, [](const DirEntry& e) {
                return !e.isFolder && e.name == project::kManifestName;
            }))
            return std::nullopt;
        HubProject found{folder, fallback};
        if (base::Result<device::Bytes> bytes = client.readFile(devJoin(folder, project::kManifestName)))
        {
            if (const std::optional<base::Json> manifest = project::parseManifest(text(*bytes)))
            {
                const std::string title = manifest->value("title", std::string());
                if (!title.empty())
                    found.title = title;
            }
        }
        return found;
    };
    std::vector<HubProject> result;
    if (singleProject)
    {
        if (std::optional<HubProject> found = projectAt("/", fallbackTitle))
            result.push_back(std::move(*found));
        return result;
    }
    base::Result<std::vector<DirEntry>> folders = client.listFolder("/sd");
    if (!folders)
        return base::fail(folders.error());
    for (const DirEntry& entry : *folders)
    {
        if (!entry.isFolder)
            continue;
        if (std::optional<HubProject> found = projectAt(devJoin("/sd", entry.name), entry.name))
            result.push_back(std::move(*found));
    }
    std::ranges::sort(result, [](const HubProject& a, const HubProject& b) { return project::jsLess(a.title, b.title); });
    return result;
}

base::Result<project::Entries> downloadProject(HubClient& client, const std::string& folder, bool singleProject,
                                               const std::stop_token& stop, const StatusReport& report)
{
    project::Entries entries;
    const std::string top = folder.size() > 1 && folder.ends_with('/') ? folder.substr(0, folder.size() - 1) : folder;
    // The root of a single-project board also holds the firmware's files.
    const bool skipFirmware = top == "/" && singleProject;
    std::size_t count = 0;
    std::function<base::Result<>(const std::string&, const std::string&)> walk =
        [&](const std::string& absolute, const std::string& relative) -> base::Result<> {
        base::Result<std::vector<DirEntry>> list = client.listFolder(absolute);
        if (!list)
            return base::fail(list.error());
        for (const DirEntry& entry : *list)
        {
            if (stop.stop_requested())
                return base::fail(device::errors::kCancelled, "Cancelled");
            const std::string childAbsolute = devJoin(absolute, entry.name);
            const std::string childRelative = project::relJoin(relative, entry.name);
            if (entry.isFolder)
            {
                if (entry.name == "__pycache__")
                    continue;
                const bool firmwareFolder = skipFirmware && holdsFirmwareFiles(childAbsolute);
                const std::size_t before = entries.files.size();
                const std::size_t at = entries.folders.size();
                entries.folders.push_back(childRelative);
                if (auto inner = walk(childAbsolute, childRelative); !inner)
                    return inner;
                // A firmware folder with nothing of the project's in it is not the project's.
                if (firmwareFolder && entries.files.size() == before && entries.folders.size() == at + 1)
                    entries.folders.erase(entries.folders.begin() + static_cast<std::ptrdiff_t>(at));
                continue;
            }
            if (skipFirmware && isFirmwareFile(childAbsolute))
                continue;
            const std::string label = tr("deviceFiles.reading", {{"name", entry.name}});
            ++count;
            if (report)
                report({label, 0, 0, static_cast<int>(count), 0});
            base::Result<device::Bytes> bytes =
                client.readFile(childAbsolute, stop, [&](std::size_t done, std::size_t total) {
                    if (report)
                        report({label, done, total, static_cast<int>(count), 0});
                });
            if (!bytes)
                return base::fail(bytes.error());
            entries.files[childRelative] = text(*bytes);
        }
        return {};
    };
    if (auto walked = walk(top, ""); !walked)
        return base::fail(walked.error());
    return entries;
}

} // namespace b2op::run
