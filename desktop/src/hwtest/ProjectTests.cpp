#include "TestList.h"

#include "project/Manifest.h"
#include "project/Paths.h"
#include "run/DeviceSync.h"
#include "run/FirmwareFiles.h"

#include <algorithm>
#include <set>

// Projects as the editor uploads them. They go into a folder of their own, which must not be there
// yet; everything else on the hub stays as it is, which the tests check by comparing every name on
// it before and after.
namespace b2op::hwtest
{

using device::asText;

namespace
{

constexpr const char* kTitle = "B2OP test project";
constexpr const char* kId = "b2op-hardware-test-project";
constexpr std::size_t kMaxNames = 20000;

/// Every file and folder below `folder`, except those in `skip`: "/sd/a/", "/sd/a/b.py", ….
void names(Context& t, const std::string& folder, const std::set<std::string>& skip, std::set<std::string>& out)
{
    for (const device::DirEntry& entry : t.need(t.hub().listFolder(folder)))
    {
        const std::string path = project::devJoin(folder, entry.name);
        if (skip.contains(path))
            continue;
        out.insert(path + (entry.isFolder ? "/" : ""));
        t.check(out.size() < kMaxNames, "more than {} files on the hub", kMaxNames);
        if (entry.isFolder)
            names(t, path, skip, out);
    }
}

std::set<std::string> tree(Context& t, const std::set<std::string>& skip)
{
    std::set<std::string> result;
    names(t, "/", skip, result);
    return result;
}

project::Project sample(const std::string& chipId)
{
    project::Project p;
    p.id = kId;
    p.title = kTitle;
    p.version = "2.23.0";
    p.files = {
        {"main.py", "print('project', 6 * 7)\n"},
        {"lib/helper.py", "VALUE = 1\n"},
        {"my notes.txt", "Árvíztűrő tükörfúrógép\r\n"},
        {"logo.png", std::string("\x89PNG\r\n\x1a\n\0\x01\x02\xff", 12), true},
    };
    p.folders = {"empty"};
    p.setMode("main.py", project::FileMode::Python);
    if (!chipId.empty())
        p.bind(chipId, std::string("main.py"), "Test hub");
    p.tidy();
    return p;
}

/// Removes what a test put on the hub, also when it fails.
class Placed
{
  public:
    Placed(Context& t, bool single, std::string root) : m_t(t), m_single(single), m_root(std::move(root)) {}
    ~Placed()
    {
        try
        {
            if (!m_single)
                removeTree(m_root);
            else
                for (const std::string& path : m_paths)
                    (void)m_t.hub().remove(path); // files first, then folders, the deepest first
        }
        catch (...)
        {
        }
    }
    /// For boards without a card: what the upload put into /, in the order to remove it.
    void setPaths(std::vector<std::string> paths) { m_paths = std::move(paths); }

  private:
    void removeTree(const std::string& path)
    {
        base::Result<std::vector<device::DirEntry>> entries = m_t.hub().listFolder(path);
        if (!entries)
            return;
        for (const device::DirEntry& entry : *entries)
        {
            const std::string child = project::devJoin(path, entry.name);
            if (entry.isFolder)
                removeTree(child);
            else
                (void)m_t.hub().remove(child);
        }
        (void)m_t.hub().remove(path);
    }

    Context& m_t;
    bool m_single;
    std::string m_root;
    std::vector<std::string> m_paths;
};

std::string roundTrip(Context& t)
{
    device::HubClient& hub = t.hub();
    const bool single = !t.board().has("sd") || t.folder().starts_with("/b2op-test");
    const project::Project p = sample(hub.hello().chipId);
    const std::string root = run::projectRootOn(single, p.title);
    const std::string device = "hwtest:" + hub.hello().chipId;
    run::UploadRecords records({});

    // Where it goes must be free: nothing of the user's is replaced.
    if (single)
    {
        const std::optional<run::RootClaim> claim = t.need(run::checkRoot(hub, p, device, records));
        std::vector<std::string> theirs;
        if (claim)
        {
            for (const std::string& entry : claim->entries)
            {
                if (entry != project::devBaseName(t.folder()) + "/")
                    theirs.push_back(entry);
            }
        }
        if (!theirs.empty())
            Context::skip("projectThere", {{"folder", "/"}});
    }
    else
    {
        for (const device::DirEntry& entry : t.need(hub.listFolder("/sd")))
        {
            if (entry.name == project::devBaseName(root))
                Context::skip("projectThere", {{"folder", root}});
        }
    }
    const std::set<std::string> skipped{t.folder(), root};
    const std::set<std::string> before = tree(t, skipped);
    std::size_t bytes = 0;
    for (const project::ProjectFile& file : p.files)
        bytes += file.content.size();
    double seconds = 0;
    {
        Placed placed(t, single, root);
        if (single)
        {
            // Removed in this order afterwards: files, then the folders below / that the upload made.
            std::vector<std::string> paths;
            for (const project::ProjectFile& file : p.files)
                paths.push_back(run::devicePathOn(true, p.title, file.path));
            paths.push_back("/" + std::string(project::kManifestName));
            std::vector<std::string> folders;
            for (const std::string& folder : p.folders)
                folders.push_back(run::devicePathOn(true, p.title, folder));
            for (const project::ProjectFile& file : p.files)
                for (const std::string& folder : project::ancestorDirs(file.path))
                    folders.push_back(run::devicePathOn(true, p.title, folder));
            std::ranges::sort(folders, [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
            folders.erase(std::unique(folders.begin(), folders.end()), folders.end());
            for (const std::string& folder : folders)
            {
                // A folder that was there before stays.
                if (!before.contains(folder + "/") && !run::holdsFirmwareFiles(folder))
                    paths.push_back(folder);
            }
            placed.setPaths(std::move(paths));
        }

        // The first upload sends everything, the next ones only what changed.
        const auto start = Clock::now();
        run::SyncResult result = t.need(run::syncProject(hub, p, single, device, records, {.all = true}, t.stop(), {}));
        seconds = std::chrono::duration<double>(Clock::now() - start).count();
        t.check(result.uploaded == static_cast<int>(p.files.size()), "{} files uploaded", result.uploaded);
        for (const project::ProjectFile& file : p.files)
        {
            const std::string path = run::devicePathOn(single, p.title, file.path);
            t.check(asText(t.need(hub.readFile(path, t.stop()))) == file.content, "{} is not what was uploaded", path);
        }
        const std::string manifest(asText(t.need(hub.readFile(project::devJoin(root, project::kManifestName)))));
        t.check(manifest == run::hubManifest(p), "the manifest on the hub differs");
        t.check(manifest.contains("\"entry\": \"main.py\"") && !manifest.contains("\"sources\""),
                "the manifest on the hub is not the hub's copy");
        t.check(t.need(hub.listFolder(project::devJoin(root, "empty"))).empty(), "the empty folder is missing");
        result = t.need(run::syncProject(hub, p, single, device, records, {}, t.stop(), {}));
        t.check(result.uploaded == 0, "{} unchanged files uploaded again", result.uploaded);
        project::Project changed = p;
        changed.file("lib/helper.py")->content = "VALUE = 2\n";
        result = t.need(run::syncProject(hub, changed, single, device, records, {}, t.stop(), {}));
        t.check(result.uploaded == 1 && result.unchanged == 3, "{} uploaded, {} unchanged instead of 1 and 3",
                result.uploaded, result.unchanged);

        // It runs where the editor starts it.
        t.forgetEvents();
        (void)t.takeOutput();
        t.need(hub.run(run::devicePathOn(single, p.title, "main.py")));
        const Context::Ending ending = t.waitForEnd();
        t.check(ending.ok, "the program failed: {}", ending.message);
        // The simulated hub has no Python: it prints nothing.
        if (!t.isSimulated())
            t.check(ending.output.contains("project 42"), "it printed \"{}\"", ending.output);

        // "Open from hub" finds it, and gets it back as it went up.
        const std::vector<run::HubProject> found = t.need(run::listHubProjects(hub, single, "project"));
        const auto mine = std::ranges::find(found, root, &run::HubProject::folder);
        t.check(mine != found.end() && mine->title == kTitle, "the project is not listed");
        const project::Imported back =
            project::projectFromEntries(t.need(run::downloadProject(hub, root, single, t.stop(), {})), "x");
        t.check(back.project.id == kId && back.project.title == kTitle, "id or title differ");
        t.check(back.project.hubs.size() == 1 && back.project.hubs[0].entry == "main.py", "the binding differs");
        t.check(back.project.files.size() == p.files.size(), "{} files instead of {}", back.project.files.size(),
                p.files.size());
        for (const project::ProjectFile& file : changed.files)
        {
            const project::ProjectFile* there = back.project.file(project::deviceRelPath(file.path));
            t.check(there && there->content == file.content && there->binary == file.binary, "{} came back changed",
                    file.path);
        }
        t.check(std::ranges::find(back.project.folders, "empty") != back.project.folders.end(),
                "the empty folder did not come back");
        if (single)
        {
            // Not one of the firmware's files is in the project.
            for (const project::ProjectFile& file : back.project.files)
                t.check(!run::isFirmwareFile("/" + file.path), "{} of the firmware came along", file.path);
        }
    } // the project goes again

    // Everything else on the hub is as it was.
    const std::set<std::string> after = tree(t, skipped);
    for (const std::string& name : before)
        t.check(after.contains(name), "{} is gone", name);
    for (const std::string& name : after)
        t.check(before.contains(name), "{} is new", name);
    return fmt::format("{} files, {:.1f} kB/s, {} other names unchanged", p.files.size(),
                       static_cast<double>(bytes) / 1000 / std::max(seconds, 0.001), before.size());
}

constexpr Test kTests[] = {
    {"projects", "roundTrip", roundTrip},
};

} // namespace

std::span<const Test> projectTests()
{
    return kTests;
}

} // namespace b2op::hwtest
