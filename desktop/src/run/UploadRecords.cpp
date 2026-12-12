#include "run/UploadRecords.h"

#include "base/Json.h"
#include "base/Log.h"

namespace b2op::run
{

using base::Json;

UploadRecords::UploadRecords(std::filesystem::path file) : m_file(std::move(file))
{
    load();
}

void UploadRecords::load()
{
    if (m_file.empty())
        return;
    const base::Result<Json> data = base::readJsonFile(m_file);
    if (!data || !data->is_object() || !data->contains("projects") || !(*data)["projects"].is_object())
        return;
    for (const auto& [project, devices] : (*data)["projects"].items())
    {
        if (!devices.is_object())
            continue;
        for (const auto& [device, files] : devices.items())
        {
            if (!files.is_object())
                continue;
            for (const auto& [path, hash] : files.items())
            {
                if (hash.is_string())
                    m_records[project][device][path] = hash.get<std::string>();
            }
        }
    }
}

UploadRecords::Files UploadRecords::of(const std::string& projectId, const std::string& deviceKey) const
{
    const std::lock_guard lock(m_mutex);
    const auto project = m_records.find(projectId);
    if (project == m_records.end())
        return {};
    const auto device = project->second.find(deviceKey);
    return device == project->second.end() ? Files{} : device->second;
}

void UploadRecords::record(const std::string& projectId, const std::string& deviceKey, const std::string& path,
                           const std::string& hash)
{
    const std::lock_guard lock(m_mutex);
    m_records[projectId][deviceKey][path] = hash;
    m_changed = true;
}

void UploadRecords::forget(const std::string& projectId, const std::string& deviceKey)
{
    const std::lock_guard lock(m_mutex);
    if (const auto project = m_records.find(projectId); project != m_records.end())
        m_changed = project->second.erase(deviceKey) > 0 || m_changed;
}

void UploadRecords::forgetDevice(const std::string& deviceKey)
{
    const std::lock_guard lock(m_mutex);
    for (auto& [project, devices] : m_records)
        m_changed = devices.erase(deviceKey) > 0 || m_changed;
}

void UploadRecords::forgetProject(const std::string& projectId)
{
    const std::lock_guard lock(m_mutex);
    m_changed = m_records.erase(projectId) > 0 || m_changed;
}

void UploadRecords::save()
{
    Json data;
    {
        const std::lock_guard lock(m_mutex);
        if (!m_changed || m_file.empty())
            return;
        m_changed = false;
        data = Json{{"version", 1}, {"projects", Json::object()}};
        for (const auto& [project, devices] : m_records)
        {
            if (devices.empty())
                continue;
            Json& out = data["projects"][project];
            for (const auto& [device, files] : devices)
                for (const auto& [path, hash] : files)
                    out[device][path] = hash;
        }
    }
    if (const base::Result<> written = base::writeJsonFile(m_file, data); !written)
        base::log::warning("Upload records not saved: {}", written.error().detail);
}

} // namespace b2op::run
