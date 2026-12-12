#include "project/Folder.h"

#include "base/Files.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "project/ErrorKeys.h"
#include "project/Paths.h"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <system_error>

namespace b2op::project
{

namespace fs = std::filesystem;

namespace
{

constexpr std::string_view kSkipFolders[] = {"__pycache__", "node_modules", ".git", ".venv", ".idea", ".vscode"};

std::unexpected<base::Error> folderError(const char* key, const fs::path& folder, const std::string& detail)
{
    const std::string name = base::pathToUtf8(folder);
    return base::fail(key, fmt::format("{}: {}", name, detail), {{"folder", name}});
}

Stamp stampOf(const fs::directory_entry& entry)
{
    std::error_code error;
    const auto time = entry.last_write_time(error);
    const std::uintmax_t size = entry.file_size(error);
    return {error ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count()), error ? 0 : size};
}

Stamp stampOf(const fs::path& file)
{
    std::error_code error;
    const auto time = fs::last_write_time(file, error);
    if (error)
        return {};
    const std::uintmax_t size = fs::file_size(file, error);
    return {static_cast<std::int64_t>(time.time_since_epoch().count()), error ? 0 : size};
}

/// What a walk through a project folder finds.
struct Walked
{
    /// Project files and the manifest: relative path → stamp.
    std::map<std::string, Stamp> files;
    std::vector<std::string> folders;
    /// Names of files in the originals folder.
    std::set<std::string> originals;
};

bool skipFile(std::string_view name)
{
    return name.starts_with('.');
}

base::Result<> walk(const fs::path& root, const fs::path& folder, const std::string& prefix, Walked& out)
{
    std::error_code error;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error);
    if (error)
        return folderError(errors::kReadFolder, folder, error.message());
    for (; it != fs::directory_iterator(); it.increment(error))
    {
        if (error)
            return folderError(errors::kReadFolder, folder, error.message());
        const fs::directory_entry& entry = *it;
        const std::string name = base::pathToUtf8(entry.path().filename());
        const std::string path = prefix + name;
        std::error_code typeError;
        if (entry.is_directory(typeError))
        {
            if (prefix.empty() && name == kOriginalsDir)
            {
                for (const fs::directory_entry& original : fs::directory_iterator(entry.path(), typeError))
                {
                    if (original.is_regular_file(typeError))
                        out.originals.insert(base::pathToUtf8(original.path().filename()));
                }
                continue;
            }
            if (skipFolderName(name))
                continue;
            out.folders.push_back(path);
            if (auto walked = walk(root, entry.path(), path + "/", out); !walked)
                return walked;
            continue;
        }
        if (!entry.is_regular_file(typeError) || skipFile(name))
            continue;
        if (out.files.size() >= kMaxFiles)
            return base::fail(errors::kTooManyFiles, base::pathToUtf8(root), {{"max", std::to_string(kMaxFiles)}});
        out.files[path] = stampOf(entry);
    }
    return {};
}

base::Result<Walked> walkFolder(const fs::path& folder)
{
    Walked walked;
    std::error_code error;
    if (!fs::is_directory(folder, error))
        return folderError(errors::kReadFolder, folder, error ? error.message() : "not a folder");
    if (auto result = walk(folder, folder, "", walked); !result)
        return base::fail(result.error());
    return walked;
}

fs::path fileIn(const fs::path& folder, std::string_view path)
{
    return folder / base::pathFromUtf8(path);
}

std::string hashOf(const base::Json& source)
{
    return source.is_object() && source.contains("hash") && source["hash"].is_string()
               ? source["hash"].get<std::string>()
               : std::string();
}

} // namespace

std::string contentHash(std::string_view bytes)
{
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const char c : bytes)
    {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3ull;
    }
    return fmt::format("{:016x}:{}", hash, bytes.size());
}

bool skipFolderName(std::string_view name)
{
    return name.starts_with('.') || std::ranges::find(kSkipFolders, name) != std::end(kSkipFolders);
}

base::Result<FolderRead> readProjectFolder(const fs::path& folder)
{
    base::Result<Walked> walked = walkFolder(folder);
    if (!walked)
        return base::fail(walked.error());
    FolderRead result;
    Entries entries;
    entries.folders = walked->folders;
    for (const auto& [path, stamp] : walked->files)
    {
        if (stamp.size > kMaxFileBytes)
        {
            result.tooLarge.push_back(path);
            continue;
        }
        base::Result<std::string> bytes = base::readFile(fileIn(folder, path));
        if (!bytes)
            return base::fail(bytes.error());
        result.state.written[path] = contentHash(*bytes);
        result.state.stamps[path] = stamp;
        entries.files[path] = std::move(*bytes);
    }
    // Originals count only if their bytes have the hash in their name.
    if (const auto manifest = entries.files.find(std::string(kManifestName)); manifest != entries.files.end())
    {
        if (const std::optional<base::Json> parsed = parseManifest(manifest->second);
            parsed && parsed->contains("sources") && (*parsed)["sources"].is_object())
        {
            for (const auto& [path, source] : (*parsed)["sources"].items())
            {
                const std::string hash = hashOf(source);
                if (hash.empty() || !walked->originals.contains(hash))
                    continue;
                const base::Result<std::string> bytes =
                    base::readFile(folder / base::pathFromUtf8(kOriginalsDir) / base::pathFromUtf8(hash));
                if (bytes && base::sha256Hex(*bytes) == hash)
                    entries.originals.insert(hash);
            }
        }
    }
    result.imported = projectFromEntries(entries, base::pathToUtf8(folder.filename()));
    result.state.folders.insert(walked->folders.begin(), walked->folders.end());
    // Skipped files were read, but are not the project's: never delete them.
    for (const std::string& skipped : result.imported.skipped)
        result.state.written.erase(skipped);

    std::map<std::string, std::vector<std::string>> byCase;
    for (const auto& [path, stamp] : walked->files)
        byCase[foldCase(path)].push_back(path);
    for (const auto& [folded, paths] : byCase)
    {
        if (paths.size() > 1)
            result.caseConflicts.insert(result.caseConflicts.end(), paths.begin(), paths.end());
    }
    return result;
}

base::Result<> writeProjectFolder(const fs::path& folder, const Project& project, DiskState& state,
                                  const std::map<std::string, std::string>& originals,
                                  std::vector<std::string>* changedOnDisk)
{
    // Changed by somebody else since it was read or written here.
    const auto changedOutside = [&](const std::string& path, const fs::path& file) {
        if (!changedOnDisk)
            return false;
        std::error_code missing;
        const bool exists = fs::exists(file, missing);
        const auto known = state.stamps.find(path);
        if (known == state.stamps.end())
            return exists;
        return exists && stampOf(file) != known->second;
    };
    std::error_code error;
    fs::create_directories(folder, error);
    if (error)
        return folderError(errors::kWriteFolder, folder, error.message());

    std::vector<std::pair<std::string, const std::string*>> files;
    const std::string manifest = manifestText(project);
    files.emplace_back(std::string(kManifestName), &manifest);
    for (const ProjectFile& file : project.files)
        files.emplace_back(file.path, &file.content);

    std::set<std::string> folders(project.folders.begin(), project.folders.end());
    for (const ProjectFile& file : project.files)
    {
        for (std::string& parent : ancestorDirs(file.path))
            folders.insert(std::move(parent));
    }
    for (const std::string& path : folders)
    {
        fs::create_directories(fileIn(folder, path), error);
        if (error)
            return folderError(errors::kWriteFolder, fileIn(folder, path), error.message());
    }

    for (const auto& [hash, bytes] : originals)
    {
        const fs::path target = folder / base::pathFromUtf8(kOriginalsDir) / base::pathFromUtf8(hash);
        if (fs::exists(target, error))
            continue;
        if (auto written = base::writeFile(target, bytes); !written)
            return written;
    }

    for (const auto& [path, content] : files)
    {
        const std::string hash = contentHash(*content);
        const auto known = state.written.find(path);
        if (known != state.written.end() && known->second == hash)
            continue;
        const fs::path target = fileIn(folder, path);
        if (changedOutside(path, target))
        {
            changedOnDisk->push_back(path);
            continue;
        }
        if (auto written = base::writeFile(target, *content); !written)
            return written;
        state.written[path] = hash;
        state.stamps[path] = stampOf(target);
    }

    for (auto it = state.written.begin(); it != state.written.end();)
    {
        const std::string& path = it->first;
        const bool kept = std::ranges::any_of(files, [&](const auto& f) { return f.first == path; });
        if (kept)
        {
            ++it;
            continue;
        }
        if (changedOutside(path, fileIn(folder, path)))
        {
            // Somebody else's now: left alone, and found again as a new file.
            state.stamps.erase(path);
            it = state.written.erase(it);
            continue;
        }
        fs::remove(fileIn(folder, path), error);
        if (error && error != std::errc::no_such_file_or_directory)
            return folderError(errors::kWriteFolder, fileIn(folder, path), error.message());
        state.stamps.erase(path);
        it = state.written.erase(it);
    }

    // Folders the project dropped go when they are empty, the deepest first.
    std::vector<std::string> dropped;
    for (const std::string& path : state.folders)
    {
        if (!folders.contains(path))
            dropped.push_back(path);
    }
    std::ranges::sort(dropped, [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
    for (const std::string& path : dropped)
    {
        std::error_code ignored;
        fs::remove(fileIn(folder, path), ignored); // only removes an empty folder
    }
    state.folders = std::move(folders);
    return {};
}

base::Result<DiskChanges> diskChanges(const fs::path& folder, const DiskState& state)
{
    base::Result<Walked> walked = walkFolder(folder);
    if (!walked)
        return base::fail(walked.error());
    DiskChanges changes;
    for (const auto& [path, stamp] : walked->files)
    {
        const auto known = state.stamps.find(path);
        if (known == state.stamps.end())
        {
            if (stamp.size <= kMaxFileBytes)
                changes.added.push_back(path);
        }
        else if (known->second != stamp)
        {
            changes.changed.push_back(path);
        }
    }
    for (const auto& [path, stamp] : state.stamps)
    {
        if (!walked->files.contains(path))
            changes.removed.push_back(path);
    }
    return changes;
}

base::Result<std::string> readProjectFile(const fs::path& folder, const std::string& path, DiskState& state)
{
    const fs::path file = fileIn(folder, path);
    base::Result<std::string> bytes = base::readFile(file);
    if (!bytes)
        return bytes;
    state.written[path] = contentHash(*bytes);
    state.stamps[path] = stampOf(file);
    return bytes;
}

std::map<std::string, std::string> readOriginals(const fs::path& folder, const Project& project)
{
    std::map<std::string, std::string> result;
    for (const auto& [path, source] : project.sources.items())
    {
        const std::string hash = hashOf(source);
        if (hash.empty() || result.contains(hash))
            continue;
        if (base::Result<std::string> bytes =
                base::readFile(folder / base::pathFromUtf8(kOriginalsDir) / base::pathFromUtf8(hash)))
            result[hash] = std::move(*bytes);
    }
    return result;
}

bool looksLikeProject(const fs::path& folder)
{
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder, error))
    {
        std::error_code typeError;
        if (!entry.is_regular_file(typeError))
            continue;
        const std::string name = base::pathToUtf8(entry.path().filename());
        if (name == kManifestName || (name.ends_with(".py") && !name.starts_with('.')))
            return true;
    }
    return false;
}

} // namespace b2op::project
