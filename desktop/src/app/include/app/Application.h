#pragma once

#include "base/MainQueue.h"
#include "base/Paths.h"
#include "settings/SettingsFile.h"

#include <memory>
#include <string>
#include <vector>

namespace b2op::app
{

/// Owns the state every other module works with. Lives on the main thread.
class Application
{
  public:
    static base::Result<Application> create();

    const base::Paths& paths() const { return m_paths; }
    base::MainQueue& mainQueue() { return *m_mainQueue; }
    settings::SettingsFile& settings() { return m_settings; }

  private:
    explicit Application(base::Paths paths);

    base::Paths m_paths;
    /// Not movable itself, and other threads keep references to it.
    std::unique_ptr<base::MainQueue> m_mainQueue;
    settings::SettingsFile m_settings;
};

/// The whole program. Returns its exit code.
int runApplication(const std::vector<std::string>& arguments);

} // namespace b2op::app
