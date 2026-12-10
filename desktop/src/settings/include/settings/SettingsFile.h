#pragma once

#include "settings/Settings.h"

#include <chrono>
#include <filesystem>
#include <optional>

namespace b2op::settings
{

/// settings.json: read once at the start, written a moment after changes.
class SettingsFile
{
  public:
    using Clock = std::chrono::steady_clock;

    /// Reads the file. A missing one gives the defaults; so does a damaged one, see error().
    explicit SettingsFile(std::filesystem::path file);

    Settings& settings() { return m_settings; }
    const Settings& settings() const { return m_settings; }

    /// Why the file could not be used.
    const std::optional<base::Error>& error() const { return m_error; }
    /// Renames a damaged file, so that the next save does not destroy what the user may want
    /// to repair. Returns the new name.
    base::Result<std::filesystem::path> keepDamagedFile();

    /// Call regularly: writes when the last change is `kDelay` old, so that dragging a slider
    /// does not write for every pixel.
    base::Result<> saveWhenSettled(Clock::time_point now);
    /// Writes changes now, if there are any.
    base::Result<> save();
    /// When saveWhenSettled() wants to be called next.
    std::optional<Clock::time_point> nextSave() const { return m_saveAt; }

    static constexpr std::chrono::milliseconds kDelay{500};

  private:
    std::filesystem::path m_file;
    Settings m_settings;
    std::optional<base::Error> m_error;
    unsigned m_seenRevision = 0;
    unsigned m_savedRevision = 0;
    std::optional<Clock::time_point> m_saveAt;
};

} // namespace b2op::settings
