#pragma once

#include "base/Json.h"
#include "base/MainQueue.h"
#include "base/Paths.h"
#include "base/ToolLocator.h"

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
    const base::ToolLocator& tools() const { return m_tools; }

  private:
    Application(base::Paths paths, base::ToolLocator tools);

    base::Paths m_paths;
    std::unique_ptr<base::MainQueue> m_mainQueue;
    base::ToolLocator m_tools;
};

/// Paths of external programs from settings.json: { "tools": { "python3": "/path" } }.
/// Entries that make no sense are left out.
std::map<base::Tool, std::filesystem::path> toolSettings(const base::Json& settings);

/// The whole program. Returns its exit code.
int runApplication(const std::vector<std::string>& arguments);

} // namespace b2op::app
