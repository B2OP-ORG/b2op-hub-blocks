#pragma once

#include "base/Result.h"
#include "device/HubClient.h"
#include "project/Manifest.h"
#include "project/Project.h"
#include "run/UploadRecords.h"

#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

// Projects on hubs: hubs with an SD card keep them in /sd/<project>/, boards without one hold a
// single project in /, next to the firmware's files. Ported from src/run/deviceSync.ts and the
// hub parts of src/ui/actions/device.ts. Everything here blocks: call it on a session's thread.
namespace b2op::run
{

/// Where a project goes on a hub with an SD card.
std::string projectRoot(const std::string& title);
/// On a hub: "/" for a single-project board, else /sd/<project>.
std::string projectRootOn(bool singleProject, const std::string& title);
/// Absolute path of a project file on a hub.
std::string devicePathOn(bool singleProject, const std::string& title, const std::string& path);

/// Fingerprint of a file for the upload records.
std::string uploadHash(const project::ProjectFile& file);
/// The text of the manifest that goes to the hub: no sources, hub paths as on the hub.
std::string hubManifest(const project::Project& project);

/// Progress of a transfer, for whoever shows it.
struct TransferStatus
{
    /// Translated: "Uploading main.py…".
    std::string label;
    std::size_t done = 0;
    std::size_t total = 0;
    /// 1-based; 0 when it is not one of several files.
    int fileIndex = 0;
    int fileCount = 0;
};
using StatusReport = std::function<void(const TransferStatus& status)>;

/// Creates every folder in `folders` (absolute) that is not there yet. Fails when a file is in
/// the way.
base::Result<> ensureFolders(device::HubClient& client, const std::vector<std::string>& folders);

/// What a single-project board holds that is not the project's.
struct RootClaim
{
    /// Title of the editor project found there, if any.
    std::string existing;
    /// Top-level entries that would go: "name" or "name/".
    std::vector<std::string> entries;
};
/// Looks at the root of a single-project board. Nothing: it is empty or holds this project
/// already. An empty board makes its upload records stale; they are forgotten.
base::Result<std::optional<RootClaim>> checkRoot(device::HubClient& client, const project::Project& project,
                                                 const std::string& deviceKey, UploadRecords& records);
/// Deletes everything there except the firmware's files, and every record of the device.
base::Result<> clearRoot(device::HubClient& client, const std::string& deviceKey, UploadRecords& records,
                         const std::stop_token& stop, const StatusReport& report);

struct SyncOptions
{
    /// Every file, not only the changed ones.
    bool all = false;
    /// Only these files (still as `all` says).
    std::vector<std::string> only;
    /// Only the manifest.
    bool manifestOnly = false;
};
struct SyncResult
{
    int uploaded = 0;
    int unchanged = 0;
};
/// Files that an upload of changes would send to a device.
std::vector<std::string> changedFiles(const project::Project& project, const UploadRecords::Files& uploaded);
/// Uploads a project. The upload records are updated file by file, so that an interrupted
/// upload is not repeated.
base::Result<SyncResult> syncProject(device::HubClient& client, const project::Project& project, bool singleProject,
                                     const std::string& deviceKey, UploadRecords& records, const SyncOptions& options,
                                     const std::stop_token& stop, const StatusReport& report);

/// A project on a hub, found by its manifest.
struct HubProject
{
    std::string folder;
    std::string title;
};
base::Result<std::vector<HubProject>> listHubProjects(device::HubClient& client, bool singleProject,
                                                      const std::string& fallbackTitle);
/// The files of a project folder on a hub, without the firmware's.
base::Result<project::Entries> downloadProject(device::HubClient& client, const std::string& folder,
                                               bool singleProject, const std::stop_token& stop,
                                               const StatusReport& report);

} // namespace b2op::run
