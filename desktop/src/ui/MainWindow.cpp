#include "ui/MainWindow.h"
#include "ui/Touch.h"

#include "base/BuildInfo.h"
#include "base/Files.h"
#include "base/Json.h"
#include "base/Log.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "settings/Schema.h"
#include "ui/Look.h"
#include "ui/SystemFilePicker.h"

#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdl3.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace b2op::ui
{

using namespace std::chrono_literals;
using Clock = FramePacer::Clock;

namespace
{

constexpr const char* kDrawingError = "desktop.errors.drawing";
constexpr int kMinWidth = 800;
constexpr int kMinHeight = 500;
/// Longest time between the presses of a double click, in nanoseconds.
constexpr unsigned long long kDoubleClickNs = 500'000'000;

std::vector<std::string> systemLanguages()
{
    std::vector<std::string> result;
    int count = 0;
    SDL_Locale** const locales = SDL_GetPreferredLocales(&count);
    for (int i = 0; locales && i < count; ++i)
        result.push_back(locales[i]->country ? std::string(locales[i]->language) + "-" + locales[i]->country
                                             : locales[i]->language);
    SDL_free(locales);
    return result;
}

} // namespace

namespace
{

base::Result<> startDisplay()
{
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        return base::fail(kDrawingError, std::string("There is no display: ") + SDL_GetError());
    // SDL likes to show pictures from memory with OpenGL. Our software renderer is there for
    // computers where that is slow or broken. Wayland has no other way in SDL.
    const bool wayland = std::string_view(SDL_GetCurrentVideoDriver()) == "wayland";
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, wayland ? nullptr : "0");
    return {};
}

} // namespace

base::Result<std::unique_ptr<MainWindow>> MainWindow::create(Needs needs)
{
    std::unique_ptr<MainWindow> window(new MainWindow(std::move(needs)));
    if (base::Result<> started = window->start(); !started)
        return base::fail(std::move(started.error()));
    return window;
}

base::Result<> MainWindow::start()
{
    if (!m_needs.paths.resources)
        return base::fail(kDrawingError, "The installation is incomplete: no resources found");

    SDL_SetAppMetadata(std::string(base::kAppName).c_str(), std::string(base::appVersion()).c_str(),
                       std::string(base::kAppId).c_str()); // the name of our .desktop file
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "none");      // input methods show their own window
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    // The click that brings the window to the front also does something, as everywhere.
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (base::Result<> display = startDisplay(); !display)
        return display;
    m_hasSdl = true;
    m_hasGamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (!m_hasGamepads)
        base::log::warning("No gamepads: {}", SDL_GetError());

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // see saveState()
    io.LogFilename = nullptr;
    io.IniSavingRate = 1;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    const std::filesystem::path& resources = *m_needs.paths.resources;
    base::Result<i18n::Translations> translations = i18n::Translations::load(resources / "generated" / "i18n");
    if (!translations)
        return base::fail(std::move(translations.error()));
    i18n::setTranslations(std::move(*translations));
    if (base::Result<> look = loadLook(resources); !look)
        return look;

    if (const base::Result<base::Json> place = base::readJsonFile(windowFile()); place && place->is_object())
    {
        const auto number = [&](const char* key) { return place->value(key, 0); };
        if (number("width") >= kMinWidth && number("height") >= kMinHeight)
            m_place = {number("x"), number("y"), number("width"), number("height")};
        m_maximised = place->value("maximised", false);
    }
    base::Result<> opened = openWindow(wantedRenderer());
    if (!opened && std::string_view(SDL_GetCurrentVideoDriver()) == "wayland")
    {
        // With SDL, Wayland needs OpenGL even for a picture from memory. X11 does not, and
        // nearly every Wayland desktop has it too.
        base::log::warning("Wayland does not work, trying X11: {}", opened.error().detail);
        closeWindow();
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE);
        opened = startDisplay();
        if (opened)
            opened = openWindow(wantedRenderer());
    }
    if (!opened)
        return opened;

    m_ui = std::make_unique<MainUi>(MainUi::Needs{
        .settings = m_needs.settings,
        .queue = m_needs.queue,
        .paths = m_needs.paths,
        .devices = m_needs.devices,
        .systemLanguages = systemLanguages(),
        .quit = [this] { m_quit = true; },
        .rendererKey =
            [this] {
                return std::string(m_renderer->usesGraphicsCard() ? "desktop.settings.rendererGpu"
                                                                  : "desktop.settings.rendererSoftware");
            },
        .gallery = m_needs.gallery,
        .simulatedHubs = m_needs.simulatedHubs,
        .window =
            {
                .minimise = [this] { SDL_MinimizeWindow(m_window); },
                .toggleMaximised = [this] { toggleMaximised(); },
                .maximised = [this] { return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MAXIMIZED) != 0; },
            },
    });
    m_ui->setSystemPicker(
        std::make_unique<SystemFilePicker>(m_needs.queue, [this] { return m_window; }, m_ui->builtInPicker()));
    if (const base::Result<std::string> layout = base::readFile(layoutFile()))
        m_ui->layout().load(*layout);

    if (const std::optional<base::Error>& error = m_needs.settings.error())
    {
        base::log::warning("Settings not used: {}", error->detail);
        if (const auto kept = m_needs.settings.keepDamagedFile())
            m_ui->dialogs().message(
                i18n::tr("desktop.settings.ignoredTitle"),
                i18n::tr("desktop.settings.ignoredBody", {{"file", base::pathToUtf8(kept->filename())}}));
    }

    setFramePacer(&m_pacer);
    m_wakeEvent = SDL_RegisterEvents(1);
    m_needs.queue.setWakeHook([event = m_wakeEvent] {
        SDL_Event wake{};
        wake.type = event;
        SDL_PushEvent(&wake);
    });
    SDL_AddEventWatch(watchEvent, this);
    return {};
}

MainWindow::~MainWindow()
{
    SDL_RemoveEventWatch(watchEvent, this);
    m_needs.queue.setWakeHook({});
    setFramePacer(nullptr);
    if (m_ui)
        saveState(true);
    m_ui.reset();
    closeWindow();
    if (ImGui::GetCurrentContext())
        ImGui::DestroyContext();
    if (m_hasSdl)
        SDL_Quit();
}

// ── Window and renderer ──────────────────────────────────────────────────────────────────

std::string_view MainWindow::wantedRenderer() const
{
    return m_needs.renderer.empty() ? m_needs.settings.settings().get(settings::kRenderer)
                                    : std::string_view(m_needs.renderer);
}

base::Result<> MainWindow::openWindow(std::string_view wanted)
{
    m_currentRenderer = wanted;
    SDL_Rect screen{0, 0, 1280, 800};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &screen);
    const int width = m_place ? m_place->width : std::min(1280, screen.w * 17 / 20);
    const int height = m_place ? m_place->height : std::min(800, screen.h * 17 / 20);

    const auto createWindow = [&] {
        SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (m_maximised)
            flags |= SDL_WINDOW_MAXIMIZED;
        m_ownTitleBar = wantsOwnTitleBar();
        if (m_ownTitleBar)
            flags |= SDL_WINDOW_BORDERLESS;
        m_window = SDL_CreateWindow(std::string(base::kAppName).c_str(), width, height, flags);
        if (!m_window)
            return false;
        SDL_SetWindowMinimumSize(m_window, std::min(kMinWidth, screen.w), std::min(kMinHeight, screen.h));
        SDL_SetWindowHitTest(
            m_window,
            [](SDL_Window* window, const SDL_Point* point, void* self) {
                return static_cast<SDL_HitTestResult>(hitTest(window, point, self));
            },
            this);
        if (!m_shownTitle.empty())
            SDL_SetWindowTitle(m_window, m_shownTitle.c_str());
        // Only where it can be seen: the second display may be gone.
        if (m_place)
        {
            const SDL_Rect titleBar{m_place->x, m_place->y, m_place->width, 40};
            if (SDL_GetDisplayForRect(&titleBar) != 0)
            {
                SDL_Rect display{};
                SDL_GetDisplayUsableBounds(SDL_GetDisplayForRect(&titleBar), &display);
                if (SDL_HasRectIntersection(&titleBar, &display))
                    SDL_SetWindowPosition(m_window, m_place->x, m_place->y);
            }
        }
        return true;
    };

    if (!createWindow())
        return base::fail(kDrawingError, SDL_GetError());
    if (wanted != "software")
    {
        if (base::Result<std::unique_ptr<Renderer>> gpu = makeGpuRenderer(m_window, wanted == "gpu"))
            m_renderer = std::move(*gpu);
        else
            base::log::info("No graphics card: {}", gpu.error().detail);
    }
    if (!m_renderer)
    {
        // A window that a graphics driver has touched may not give a surface any more.
        if (wanted != "software")
        {
            SDL_DestroyWindow(m_window);
            if (!createWindow())
                return base::fail(kDrawingError, SDL_GetError());
        }
        base::Result<std::unique_ptr<Renderer>> software = makeSoftwareRenderer(m_window);
        if (!software)
            return base::fail(std::move(software.error()));
        m_renderer = std::move(*software);
    }
    base::log::info("Drawing with {} on {}", m_renderer->description(), SDL_GetCurrentVideoDriver());
    ImGui_ImplSDL3_InitForOther(m_window);
    // Every gamepad, merged, for the remote controller (ImGui's navigation leaves them alone:
    // ImGuiConfigFlags_NavEnableGamepad is off).
    ImGui_ImplSDL3_SetGamepadMode(m_hasGamepads ? ImGui_ImplSDL3_GamepadMode_AutoAll : ImGui_ImplSDL3_GamepadMode_Manual);
    SDL_ShowWindow(m_window);
    m_pacer.activity(Clock::now());
    return {};
}

void MainWindow::closeWindow()
{
    if (!m_window)
        return;
    m_renderer.reset();
    if (ImGui::GetIO().BackendPlatformUserData)
        ImGui_ImplSDL3_Shutdown();
    SDL_DestroyWindow(m_window);
    m_window = nullptr;
}

// ── Events ───────────────────────────────────────────────────────────────────────────────

void MainWindow::handleEvent(const SDL_Event& event)
{
    if (event.type == m_wakeEvent)
        return;
    ImGui_ImplSDL3_ProcessEvent(&event);
    switch (event.type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        m_ui->requestQuit();
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_OCCLUDED:
        m_hidden = true;
        m_ui->panels().hideAll(); // nothing is drawn, so nobody needs live values
        if (event.type != SDL_EVENT_WINDOW_OCCLUDED)
            m_ui->windowHidden();
        break;
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_EXPOSED:
        m_hidden = false;
        m_renderer->invalidate();
        break;
    case SDL_EVENT_RENDER_TARGETS_RESET:
    case SDL_EVENT_RENDER_DEVICE_RESET:
        m_renderer->invalidate();
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        m_ui->windowFocus(true);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        m_ui->windowFocus(false);
        break;
#ifndef _WIN32
    case SDL_EVENT_WINDOW_HIT_TEST:
        // A press that moves the window does not reach us. Windows maximises on a double click
        // by itself, X11 tells us about the presses (Wayland does not).
        if (m_lastHit == SDL_HITTEST_DRAGGABLE)
        {
            const bool near = std::abs(m_lastHitX - m_lastMoveX) <= 4 && std::abs(m_lastHitY - m_lastMoveY) <= 4;
            if (m_lastMovePress != 0 && near && event.common.timestamp - m_lastMovePress <= kDoubleClickNs)
            {
                m_lastMovePress = 0;
                toggleMaximised();
            }
            else
            {
                m_lastMovePress = event.common.timestamp;
                m_lastMoveX = m_lastHitX;
                m_lastMoveY = m_lastHitY;
            }
        }
        break;
#endif
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        // Each finger on its own, for controls held by several at once (ui/Touch.h). SDL gives
        // the place as a fraction of the window.
        if (m_window && event.tfinger.windowID == SDL_GetWindowID(m_window))
        {
            int width = 0;
            int height = 0;
            SDL_GetWindowSize(m_window, &width, &height);
            const TouchPhase phase = event.type == SDL_EVENT_FINGER_DOWN     ? TouchPhase::Down
                                     : event.type == SDL_EVENT_FINGER_MOTION ? TouchPhase::Move
                                     : event.type == SDL_EVENT_FINGER_UP     ? TouchPhase::Up
                                                                             : TouchPhase::Cancel;
            addTouch(static_cast<std::uint64_t>(event.tfinger.fingerID), phase,
                     {event.tfinger.x * static_cast<float>(width), event.tfinger.y * static_cast<float>(height)});
        }
        break;
    case SDL_EVENT_DROP_BEGIN:
        m_dropped.clear();
        break;
    case SDL_EVENT_DROP_POSITION:
        // While files are dragged over the window, the mouse moves for ImGui too: what is under
        // it can take them.
        ImGui::GetIO().AddMousePosEvent(event.drop.x, event.drop.y);
        break;
    case SDL_EVENT_DROP_FILE:
        if (event.drop.data)
            m_dropped.push_back(base::pathFromUtf8(event.drop.data));
        break;
    case SDL_EVENT_DROP_COMPLETE:
        if (!m_dropped.empty())
            m_ui->dropped(std::exchange(m_dropped, {}));
        break;
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_MOVED: {
        const SDL_WindowFlags flags = SDL_GetWindowFlags(m_window);
        m_maximised = (flags & SDL_WINDOW_MAXIMIZED) != 0;
        if (!(flags & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN)))
        {
            Place place{};
            SDL_GetWindowPosition(m_window, &place.x, &place.y);
            SDL_GetWindowSize(m_window, &place.width, &place.height);
            m_place = place;
        }
        m_placeChanged = true;
        break;
    }
    default:
        break;
    }
}

bool MainWindow::watchEvent(void* self, SDL_Event* event)
{
    // While the user drags an edge of the window, Windows does not let our loop run. SDL tells
    // us here when to draw.
    auto& window = *static_cast<MainWindow*>(self);
    if (event->type == SDL_EVENT_WINDOW_EXPOSED && event->window.data1 == 1 && !window.m_drawing &&
        SDL_GetWindowFromEvent(event) == window.m_window && window.m_frames > 0)
        window.drawFrame();
    return true;
}

bool MainWindow::wantsOwnTitleBar() const
{
    return !m_needs.settings.settings().get(settings::kSystemTitleBar);
}

void MainWindow::toggleMaximised()
{
    if (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MAXIMIZED)
        SDL_RestoreWindow(m_window);
    else
        SDL_MaximizeWindow(m_window);
}

int MainWindow::hitTest(SDL_Window* window, const SDL_Point* point, void* self)
{
    auto& main = *static_cast<MainWindow*>(self);
    // Asked while the system handles events, which may be in the middle of a frame on Windows.
    if (!main.m_drawing)
    {
        main.m_lastHit = main.frameHit(window, *point);
        main.m_lastHitX = point->x;
        main.m_lastHitY = point->y;
    }
    return main.m_lastHit;
}

int MainWindow::frameHit(SDL_Window* window, const SDL_Point& point) const
{
    if (!m_ownTitleBar || !m_ui || m_frames == 0 || window != m_window)
        return SDL_HITTEST_NORMAL;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if (!(flags & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)))
    {
        // The edges resize, a little more along them near the corners.
        const float density = std::max(SDL_GetWindowPixelDensity(window), 0.1f);
        const float unit = std::max(SDL_GetWindowDisplayScale(window) / density, 1.0f);
        const int edge = static_cast<int>(std::lround(5 * unit));
        const int corner = static_cast<int>(std::lround(16 * unit));
        int width = 0;
        int height = 0;
        SDL_GetWindowSize(window, &width, &height);
        const auto within = [](int value, int from, int to) { return value >= from && value < to; };
        const bool left = within(point.x, 0, edge);
        const bool right = within(point.x, width - edge, width);
        const bool top = within(point.y, 0, edge);
        const bool bottom = within(point.y, height - edge, height);
        const bool nearLeft = point.x < corner;
        const bool nearRight = point.x >= width - corner;
        const bool nearTop = point.y < corner;
        const bool nearBottom = point.y >= height - corner;
        if ((top && nearLeft) || (left && nearTop))
            return SDL_HITTEST_RESIZE_TOPLEFT;
        if ((top && nearRight) || (right && nearTop))
            return SDL_HITTEST_RESIZE_TOPRIGHT;
        if ((bottom && nearLeft) || (left && nearBottom))
            return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        if ((bottom && nearRight) || (right && nearBottom))
            return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (top)
            return SDL_HITTEST_RESIZE_TOP;
        if (bottom)
            return SDL_HITTEST_RESIZE_BOTTOM;
        if (left)
            return SDL_HITTEST_RESIZE_LEFT;
        if (right)
            return SDL_HITTEST_RESIZE_RIGHT;
    }
    return m_ui->movesWindow({static_cast<float>(point.x), static_cast<float>(point.y)}) ? SDL_HITTEST_DRAGGABLE
                                                                                          : SDL_HITTEST_NORMAL;
}

void MainWindow::run()
{
    while (step())
    {
    }
}

bool MainWindow::step(std::optional<std::chrono::milliseconds> limit)
{
    // How long may we sleep?
    std::optional<Clock::time_point> wake = m_needs.settings.nextSave();
    const auto consider = [&](std::optional<Clock::time_point> when) {
        if (when)
            wake = wake ? std::min(*wake, *when) : *when;
    };
    consider(m_ui->nextWake());
    if (!m_hidden)
        consider(m_pacer.nextFrame());
    if (limit)
        consider(Clock::now() + *limit);
    int timeout = -1;
    if (wake)
    {
        const auto rest = std::chrono::ceil<std::chrono::milliseconds>(*wake - Clock::now()).count();
        timeout = static_cast<int>(std::clamp<long long>(rest, 0, 60'000));
    }

    SDL_Event event;
    if (SDL_WaitEventTimeout(&event, timeout))
    {
        do
            handleEvent(event);
        while (SDL_PollEvent(&event));
        m_pacer.activity(Clock::now());
    }
    if (m_needs.queue.run() > 0)
        m_pacer.activity(Clock::now());
    m_ui->tick(Clock::now());

    if (const base::Result<> saved = m_needs.settings.saveWhenSettled(Clock::now()); !saved)
    {
        base::log::error("Settings not saved: {}", saved.error().detail);
        m_ui->notices().show(NoticeKind::Error, i18n::tr("desktop.settings.saveFailed"));
        m_pacer.activity(Clock::now());
    }
    if (m_window && wantsOwnTitleBar() != m_ownTitleBar)
    {
        m_ownTitleBar = !m_ownTitleBar;
        SDL_SetWindowBordered(m_window, !m_ownTitleBar);
        m_pacer.activity(Clock::now());
    }
    if (wantedRenderer() != m_currentRenderer)
    {
        closeWindow();
        if (const base::Result<> opened = openWindow(wantedRenderer()); !opened)
        {
            base::log::error("The window cannot be opened again: {}", opened.error().detail);
            return false;
        }
    }
    if (!m_hidden && m_pacer.isDue(Clock::now()))
        drawFrame();
    return !m_quit;
}

// ── Frames ───────────────────────────────────────────────────────────────────────────────

void MainWindow::drawFrame()
{
    m_drawing = true;
    if (!m_renderer->waitsForDisplay())
    {
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(m_window));
        const double rate = mode && mode->refresh_rate > 1 ? static_cast<double>(mode->refresh_rate) : 60;
        m_pacer.setInterval(FramePacer::Duration(1 / std::min(rate, 120.0)));
    }
    else
    {
        m_pacer.setInterval(FramePacer::Duration(0));
    }
    m_pacer.beginFrame(Clock::now());

    // With "high pixel density" one unit of the window may be several pixels; the rest of the
    // display's scale is ours.
    const float density = std::max(SDL_GetWindowPixelDensity(m_window), 0.1f);
    const float display = SDL_GetWindowDisplayScale(m_window);
    m_ui->prepareFrame(display > 0 ? display / density : 1);
    m_renderer->beginFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    m_ui->draw();
    ImGui::Render();
    if (m_ui->windowTitle() != m_shownTitle)
    {
        m_shownTitle = m_ui->windowTitle();
        SDL_SetWindowTitle(m_window, m_shownTitle.c_str());
    }
    requestImGuiAnimations(m_pacer);
    const bool good = m_renderer->draw(*ImGui::GetDrawData(), palette().appBg);
    ++m_frames;
    m_drawing = false;

    if (ImGui::GetIO().WantSaveIniSettings || m_placeChanged)
        saveState(false);
    if (!good && m_renderer->usesGraphicsCard())
    {
        // Stays so until the next start or a change of the settings.
        closeWindow();
        const std::string wanted(wantedRenderer());
        if (const base::Result<> opened = openWindow("software"); !opened)
        {
            base::log::error("{}", opened.error().detail);
            m_quit = true;
            return;
        }
        m_currentRenderer = wanted;
        m_ui->notices().show(NoticeKind::Warning, i18n::tr("desktop.notices.gpuFailed"));
    }
}

void MainWindow::saveState(bool force)
{
    ImGuiIO& io = ImGui::GetIO();
    const auto check = [](const base::Result<>& result) {
        if (!result)
            base::log::warning("Not saved: {}", result.error().detail);
    };
    if (io.WantSaveIniSettings || force)
    {
        io.WantSaveIniSettings = false;
        if (m_frames > 0)
            check(base::writeFile(layoutFile(), m_ui->layout().save()));
    }
    if (force && m_placeChanged)
    {
        base::Json json = base::Json::object();
        if (m_place)
            json = {{"x", m_place->x}, {"y", m_place->y}, {"width", m_place->width}, {"height", m_place->height}};
        json["maximised"] = m_maximised;
        check(base::writeJsonFile(windowFile(), json));
    }
    if (force)
        check(m_needs.settings.save());
}

} // namespace b2op::ui
