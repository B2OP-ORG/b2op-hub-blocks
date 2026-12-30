#pragma once

#include "FakeLinks.h"
#include "TestSupport.h"
#include "UiHarness.h"
#include "base/Paths.h"
#include "settings/Schema.h"
#include "ui/MainUi.h"

namespace b2op::test
{

/// The whole interface in memory, with its own settings folder.
class MainUiHarness
{
  public:
    using LanguageServer = std::function<base::Result<lsp::LanguageService::Setup>()>;

    /// `languageServer`: none unless given. `windowButtons`: the menu bar can be the title bar.
    explicit MainUiHarness(ImVec2 size = {1280, 800}, float scale = 1, bool gallery = false,
                           LanguageServer languageServer = {}, bool windowButtons = false)
        : ui(size, scale), settings(m_directory.path() / "settings.json"), m_paths(testPaths(m_directory.path())),
          devices({.queue = queue,
                   .serial = std::make_unique<FakeSerialPorts>(world),
                   .bluetooth = std::make_unique<FakeBluetooth>(world),
                   .portInterval = std::chrono::milliseconds(10)}),
          main({.settings = settings,
                .queue = queue,
                .paths = m_paths,
                .devices = devices,
                .systemLanguages = {"en-US"},
                .quit = [this] { hasQuit = true; },
                .rendererKey = [] { return std::string("desktop.settings.rendererSoftware"); },
                .gallery = gallery,
                .simulatedHubs = false,
                .languageServer = languageServer ? std::move(languageServer)
                                                 : [] -> base::Result<lsp::LanguageService::Setup> {
                                                       return base::fail("desktop.errors.toolNotFound", "test",
                                                                         {{"tool", "ty"}});
                                                   },
                .window = windowButtons ? ui::MainUi::Needs::WindowButtons{
                                              .minimise = [this] { ++minimised; },
                                              .toggleMaximised = [this] { maximised = !maximised; },
                                              .maximised = [this] { return maximised; },
                                          }
                                        : ui::MainUi::Needs::WindowButtons{}})
    {
        // Tests never ask the internet (a test that wants an offer turns it on, with a local server).
        settings.settings().set(settings::kFirmwareNotifications, false);
        settings.settings().set(settings::kAppUpdateCheck, false);
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        displayScale = scale;
        ui.beforeFrame = [this] {
            queue.run();
            main.tick();
            main.prepareFrame(displayScale);
        };
        ui.content = [this] { main.draw(); };
        ui.frames(5);
    }

    /// Draws frames until something is true, which other threads take part in.
    template <class Condition>
    bool waitFor(Condition condition)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!condition())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            ui.frames();
        }
        ui.frames(3);
        return true;
    }
    void wait(std::chrono::milliseconds time)
    {
        const auto end = std::chrono::steady_clock::now() + time;
        while (std::chrono::steady_clock::now() < end)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            ui.frames();
        }
    }

    /// Where projects and the program's own files go.
    const std::filesystem::path& folder() const { return m_directory.path(); }
    const base::Paths& paths() const { return m_paths; }

  private:
    /// The resources of the build, the rest in `folder`.
    static base::Paths testPaths(const std::filesystem::path& folder)
    {
        base::Paths paths = base::locatePaths().value();
        paths.state = folder / "state";
        paths.data = folder / "data";
        paths.cache = folder / "cache";
        paths.documents = folder / "Documents";
        return paths;
    }

    TemporaryDirectory m_directory; // first, because the settings file is in it

  public:
    UiHarness ui;
    base::MainQueue queue;
    settings::SettingsFile settings;
    /// What is plugged in and in range.
    std::shared_ptr<FakeWorld> world = std::make_shared<FakeWorld>();
    bool hasQuit = false;
    /// What the window buttons did.
    int minimised = 0;
    bool maximised = false;
    float displayScale = 1;

  private:
    base::Paths m_paths;

  public:
    device::DeviceManager devices;
    ui::MainUi main;
};

} // namespace b2op::test
