#include "ui/MainWindow.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "ui/Look.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <doctest/doctest.h>

#include <thread>

using namespace b2op;
using namespace std::chrono_literals;

namespace
{

SDL_Window* theWindow()
{
    SDL_Window** const all = SDL_GetWindows(nullptr);
    SDL_Window* const first = all ? all[0] : nullptr;
    SDL_free(all);
    REQUIRE(first);
    return first;
}

/// Never on the desktop of whoever runs the tests. SDL_Quit() forgets it.
void useDummyDriver()
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
}

/// The real window on SDL's dummy driver, with files in a temporary folder.
struct Fixture
{
    Fixture()
    {
        paths.state = directory.path() / "state";
        paths.config = directory.path() / "config";
        paths.data = directory.path() / "data";
        paths.documents = directory.path() / "Documents";
        settings.emplace(paths.config / "settings.json");
    }
    void open()
    {
        useDummyDriver();
        window = ui::MainWindow::create({*settings, queue, paths, devices}).value();
        run(300ms);
    }
    /// Lets the window live for a while.
    void run(std::chrono::milliseconds duration)
    {
        const auto end = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < end && open_)
            open_ = window->step(20ms);
    }
    /// As if the user had done it: an event makes the window draw.
    void command(const char* id)
    {
        window->ui().commands().run(id);
        push({.type = SDL_EVENT_WINDOW_FOCUS_GAINED});
        run(300ms);
    }
    void push(SDL_Event event)
    {
        event.window.windowID = SDL_GetWindowID(theWindow());
        SDL_PushEvent(&event);
    }

    test::TemporaryDirectory directory;
    base::Paths paths = base::locatePaths().value();
    base::MainQueue queue;
    device::DeviceManager devices{{.queue = queue}};
    std::optional<settings::SettingsFile> settings;
    std::unique_ptr<ui::MainWindow> window;
    bool open_ = true;
};

} // namespace

TEST_CASE("The window opens without a graphics card and falls asleep")
{
    Fixture f;
    f.open();
    CHECK_FALSE(f.window->renderer().usesGraphicsCard());
    CHECK(f.window->framesDrawn() > 0);
    f.run(1500ms);
    const unsigned frames = f.window->framesDrawn();
    f.run(1500ms);
    CHECK(f.window->framesDrawn() == frames);

    // Work from another thread wakes it, even if it would sleep for good.
    bool done = false;
    std::thread worker([&] {
        std::this_thread::sleep_for(100ms);
        f.queue.post([&] { done = true; });
    });
    while (!done)
        f.window->step();
    worker.join();
    f.run(100ms);
    CHECK(f.window->framesDrawn() > frames);
}

TEST_CASE("A blinking cursor costs a few frames per second")
{
    Fixture f;
    f.open();
    f.command("file.newText");
    f.run(1200ms);
    REQUIRE(ImGui::GetIO().WantTextInput);
    const unsigned frames = f.window->framesDrawn();
    f.run(2400ms); // two periods of the cursor
    CHECK(f.window->framesDrawn() - frames >= 3);
    CHECK(f.window->framesDrawn() - frames <= 6);
}

TEST_CASE("Closing the window")
{
    Fixture f;
    f.open();
    SUBCASE("without changes")
    {
        f.push({.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED});
        f.run(500ms);
        CHECK_FALSE(f.open_);
    }
    SUBCASE("asks when something is not saved")
    {
        f.command("file.newText");
        ImGui::GetIO().AddInputCharactersUTF8("text");
        f.push({.type = SDL_EVENT_WINDOW_FOCUS_GAINED});
        f.run(300ms);
        REQUIRE(f.window->ui().editors().modifiedCount() == 1);
        f.push({.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED});
        f.push({.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED});
        f.run(300ms);
        CHECK(f.open_);
        CHECK(f.window->ui().dialogs().isOpen());
    }
}

TEST_CASE("Layout, window size and settings survive a restart")
{
    Fixture f;
    f.open();
    f.window->ui().panels().setOpen("console", false);
    SDL_SetWindowSize(theWindow(), 1000, 640);
    f.settings->settings().set(settings::kZoom, 1.2);
    f.run(300ms);
    f.window.reset();
    const std::string layout = base::readFile(f.paths.state / "layout.ini").value();
    CHECK(layout.starts_with("; b2op-layout 3\n; shell {"));
    CHECK(layout.contains(R"({"id":"console","open":false)"));

    f.settings.emplace(f.paths.config / "settings.json");
    f.open();
    CHECK_FALSE(f.window->ui().panels().isOpen("console"));
    CHECK(f.window->ui().panels().isOpen("explorer"));
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(theWindow(), &width, &height);
    CHECK(width == 1000);
    CHECK(height == 640);
    CHECK(ui::scale() == doctest::Approx(1.2f));
}

TEST_CASE("Changing the renderer opens the window again")
{
    Fixture f;
    f.open();
    f.command("file.newText");
    f.settings->settings().set(settings::kRenderer, "software");
    f.run(300ms);
    CHECK(f.open_);
    CHECK(f.window->ui().editors().count() == 1);
    f.settings->settings().set(settings::kRenderer, "gpu"); // not there: stays with software
    f.run(300ms);
    CHECK_FALSE(f.window->renderer().usesGraphicsCard());
}

TEST_CASE("A damaged settings file is announced and kept")
{
    Fixture f;
    REQUIRE(base::writeFile(f.paths.config / "settings.json", "{oops"));
    f.settings.emplace(f.paths.config / "settings.json");
    f.open();
    CHECK(f.window->ui().dialogs().isOpen());
    CHECK(base::readFile(f.paths.config / "settings.damaged.json").value() == "{oops");
}

TEST_CASE("An incomplete installation is an error, not a crash")
{
    Fixture f;
    useDummyDriver();
    f.paths.resources.reset();
    CHECK_FALSE(ui::MainWindow::create({*f.settings, f.queue, f.paths, f.devices}));
    f.paths.resources = f.directory.path();
    CHECK_FALSE(ui::MainWindow::create({*f.settings, f.queue, f.paths, f.devices}));
}
