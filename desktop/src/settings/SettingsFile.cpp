#include "settings/SettingsFile.h"

#include "base/ErrorKeys.h"

#include <system_error>

namespace b2op::settings
{

SettingsFile::SettingsFile(std::filesystem::path file) : m_file(std::move(file))
{
    std::error_code error;
    if (!std::filesystem::exists(m_file, error))
        return;
    base::Result<base::Json> json = base::readJsonFile(m_file);
    if (json && json->is_object())
        m_settings = Settings(std::move(*json));
    else if (json)
        m_error = base::Error{base::errors::kInvalidJson, "not an object", {}};
    else
        m_error = std::move(json.error());
}

base::Result<std::filesystem::path> SettingsFile::keepDamagedFile()
{
    std::filesystem::path kept = m_file;
    kept.replace_extension(".damaged.json");
    std::error_code error;
    std::filesystem::rename(m_file, kept, error);
    if (error)
        return base::fail(base::errors::kFileWrite, error.message());
    return kept;
}

base::Result<> SettingsFile::saveWhenSettled(Clock::time_point now)
{
    if (m_settings.revision() != m_seenRevision)
    {
        m_seenRevision = m_settings.revision();
        m_saveAt = now + kDelay;
    }
    if (!m_saveAt || now < *m_saveAt)
        return {};
    return save();
}

base::Result<> SettingsFile::save()
{
    m_saveAt.reset();
    if (m_settings.revision() == m_savedRevision)
        return {};
    // Also after a failure: the next change tries again, not the next frame.
    m_savedRevision = m_seenRevision = m_settings.revision();
    return base::writeJsonFile(m_file, m_settings.json());
}

} // namespace b2op::settings
