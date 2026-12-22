#pragma once

#include "base/Background.h"

#include <memory>
#include <string>

namespace b2op::project
{
struct ProjectFile;
}

namespace b2op::ui
{

class ProjectUi;

/// Switching a file between Python and blocks (the web app's src/ui/editor/modeSwitch.tsx).
/// The translation runs on a thread of its own; when something would change or become raw
/// Python, a dialog shows the Python side by side before anything is replaced. The switch is
/// one step of the file's undo (Workbench::switchMode()).
class ModeSwitch
{
  public:
    explicit ModeSwitch(ProjectUi& ui);
    ~ModeSwitch();

    /// A `.py` file that is no scene can switch.
    static bool canSwitch(const project::ProjectFile& file);
    /// Starts switching a file to the other mode; opens it first so the result shows.
    void start(int project, const std::string& path);
    /// A translation is running.
    bool busy() const { return m_busy; }

  private:
    struct Result;
    void finished(int project, const std::string& path, std::string content, std::shared_ptr<Result> result);

    ProjectUi& m_ui;
    base::BackgroundThread m_worker;
    std::shared_ptr<class Progress> m_progress;
    bool m_busy = false;
    std::shared_ptr<ModeSwitch*> m_self = std::make_shared<ModeSwitch*>(this);
};

} // namespace b2op::ui
