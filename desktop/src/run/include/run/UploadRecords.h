#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <string>

namespace b2op::run
{

/// What was uploaded to which hub: per project and device, the fingerprint of each file. Only
/// changed files are sent again. Kept in a file of the app's data. Usable from every thread.
class UploadRecords
{
  public:
    /// Path → fingerprint.
    using Files = std::map<std::string, std::string>;

    /// Empty: kept in memory only.
    explicit UploadRecords(std::filesystem::path file);

    Files of(const std::string& projectId, const std::string& deviceKey) const;
    void record(const std::string& projectId, const std::string& deviceKey, const std::string& path,
                const std::string& hash);
    /// Everything about a project on a device, e.g. after its files there were deleted.
    void forget(const std::string& projectId, const std::string& deviceKey);
    /// Everything about a device: its files were replaced by another project's.
    void forgetDevice(const std::string& deviceKey);
    /// Everything about a project, e.g. after renaming it: it goes into a new folder.
    void forgetProject(const std::string& projectId);
    /// Writes changes to the file.
    void save();

  private:
    void load();

    std::filesystem::path m_file;
    mutable std::mutex m_mutex;
    /// Project id → device key → files.
    std::map<std::string, std::map<std::string, Files>> m_records;
    bool m_changed = false;
};

} // namespace b2op::run
