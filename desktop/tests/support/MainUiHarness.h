#pragma once

#include "TestSupport.h"
#include "UiHarness.h"
#include "base/Paths.h"
#include "ui/MainUi.h"

namespace b2op::test
{

/// The whole interface in memory, with its own settings folder.
class MainUiHarness
{
  public:
    explicit MainUiHarness(ImVec2 size = {1280, 800}, float scale = 1, bool gallery = false)
        : ui(size, scale), settings(m_directory.path() / "settings.json"), m_paths(base::locatePaths().value()),
          main({.settings = settings,
                .queue = queue,
                .paths = m_paths,
                .systemLanguages = {"en-US"},
                .quit = [this] { hasQuit = true; },
                .rendererKey = [] { return std::string("desktop.settings.rendererSoftware"); },
                .gallery = gallery})
    {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        displayScale = scale;
        ui.beforeFrame = [this] {
            queue.run();
            main.prepareFrame(displayScale);
        };
        ui.content = [this] { main.draw(); };
        ui.frames(5);
    }

  private:
    TemporaryDirectory m_directory; // first, because the settings file is in it

  public:
    UiHarness ui;
    base::MainQueue queue;
    settings::SettingsFile settings;
    bool hasQuit = false;
    float displayScale = 1;

  private:
    base::Paths m_paths;

  public:
    ui::MainUi main;
};

} // namespace b2op::test
