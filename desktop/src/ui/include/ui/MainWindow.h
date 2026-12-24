#pragma once

#include "ui/FramePacer.h"
#include "ui/MainUi.h"
#include "ui/render/Renderer.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

struct SDL_Window;
struct SDL_Point;
union SDL_Event;

namespace b2op::ui
{

/// The window of the operating system with its events and its renderer.
class MainWindow
{
  public:
    struct Needs
    {
        settings::SettingsFile& settings;
        base::MainQueue& queue;
        const base::Paths& paths;
        device::DeviceManager& devices;
        /// From the command line; wins over the settings. Empty or one of "auto", "gpu",
        /// "software".
        std::string renderer;
        bool gallery = false;
        bool simulatedHubs = false;
    };
    static base::Result<std::unique_ptr<MainWindow>> create(Needs needs);
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    /// Until the user quits.
    void run();
    /// Waits for something to happen, at most `limit`, and draws if it is time for it. False
    /// when the window has been closed.
    bool step(std::optional<std::chrono::milliseconds> limit = std::nullopt);

    MainUi& ui() { return *m_ui; }
    const Renderer& renderer() const { return *m_renderer; }
    unsigned framesDrawn() const { return m_frames; }

  private:
    explicit MainWindow(Needs needs) : m_needs(std::move(needs)) {}
    base::Result<> start();
    /// Creates the window with the wanted renderer, or with the software renderer.
    base::Result<> openWindow(std::string_view wanted);
    void closeWindow();
    std::string_view wantedRenderer() const;
    void handleEvent(const SDL_Event& event);
    static bool watchEvent(void* self, SDL_Event* event);
    /// Without the system's title bar: where the mouse moves or resizes the window. Returns an
    /// SDL_HitTestResult.
    static int hitTest(SDL_Window* window, const SDL_Point* point, void* self);
    int frameHit(SDL_Window* window, const SDL_Point& point) const;
    bool wantsOwnTitleBar() const;
    void toggleMaximised();
    void drawFrame();
    void saveState(bool force);
    std::filesystem::path layoutFile() const { return m_needs.paths.state / "layout.ini"; }
    std::filesystem::path windowFile() const { return m_needs.paths.state / "window.json"; }

    Needs m_needs;
    bool m_hasSdl = false;
    bool m_hasGamepads = false;
    SDL_Window* m_window = nullptr;
    std::unique_ptr<Renderer> m_renderer;
    std::unique_ptr<MainUi> m_ui;
    FramePacer m_pacer;
    std::string m_currentRenderer;
    /// Size and place while the window is not maximised.
    struct Place
    {
        int x;
        int y;
        int width;
        int height;
    };
    std::optional<Place> m_place;
    bool m_maximised = false;
    bool m_placeChanged = false;
    bool m_hidden = false;
    /// Files of a drop that is not complete yet.
    std::vector<std::filesystem::path> m_dropped;
    bool m_drawing = false;
    /// The window has no title bar of the system; the menu bar replaces it.
    bool m_ownTitleBar = false;
    std::string m_shownTitle;
    /// The last answer of hitTest(), and where.
    int m_lastHit = 0;
    int m_lastHitX = 0;
    int m_lastHitY = 0;
    /// The last press that moved the window, for double clicks.
    unsigned long long m_lastMovePress = 0;
    int m_lastMoveX = 0;
    int m_lastMoveY = 0;
    bool m_quit = false;
    unsigned m_frames = 0;
    /// Event that wakes the loop for the MainQueue.
    unsigned m_wakeEvent = 0;
};

} // namespace b2op::ui
