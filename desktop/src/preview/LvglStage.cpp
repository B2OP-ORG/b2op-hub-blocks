#include "preview/LvglStage.h"

#include "SceneBuilder.h"

#include "lvgl.h"

#include <cassert>
#include <stdexcept>
#include <thread>
#include <utility>

namespace b2op::preview
{

namespace
{

/// LVGL's clock, shared by every stage.
std::uint32_t g_ms = 0;
int g_stages = 0;
/// Milliseconds between timer runs while a new scene settles.
constexpr int kSettleStep = 20;
std::thread::id g_thread;

std::uint32_t tick()
{
    return g_ms;
}

void checkThread()
{
    if (std::this_thread::get_id() != g_thread)
        throw std::logic_error("LVGL used from a second thread");
}

void flush(lv_display_t* display, const lv_area_t*, std::uint8_t*)
{
    auto* lvgl = static_cast<LvglStage::Lvgl*>(lv_display_get_user_data(display));
    lvgl->drawn = true;
    lv_display_flush_ready(display);
}

} // namespace

LvglStage::LvglStage()
{
    if (g_stages == 0)
    {
        g_thread = std::this_thread::get_id();
        lv_init();
        lv_tick_set_cb(tick);
    }
    checkThread();
    ++g_stages;
    m_lvgl = std::make_unique<Lvgl>();
    Lvgl& l = *m_lvgl;
    l.display = lv_display_create(scene::kScreenWidth, scene::kScreenHeight);
    lv_display_set_user_data(l.display, &l);
    // RGB565 as the hub draws it (it only swaps the bytes for the LCD), into one full-screen buffer
    // that keeps the picture between frames.
    lv_display_set_color_format(l.display, LV_COLOR_FORMAT_RGB565);
    const std::uint32_t stride = lv_draw_buf_width_to_stride(scene::kScreenWidth, LV_COLOR_FORMAT_RGB565);
    l.stride = stride;
    l.buffer.assign((stride * scene::kScreenHeight + 3) / 4, 0);
    lv_display_set_buffers(l.display, l.buffer.data(), nullptr, static_cast<std::uint32_t>(l.buffer.size() * 4), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(l.display, flush);
    l.createInput();
}

LvglStage::~LvglStage()
{
    checkThread();
    m_lvgl->clear();
    if (m_lvgl->indev)
        lv_indev_delete(m_lvgl->indev);
    if (m_lvgl->display)
        lv_display_delete(m_lvgl->display);
    m_lvgl.reset();
    if (--g_stages == 0)
        lv_deinit();
}

void LvglStage::build(const scene::SceneDoc& doc, const ImageLoader& images)
{
    checkThread();
    m_problems = buildScene(*m_lvgl, doc, images);
    // As a program's loop does on the hub: animations that start when others end (a scrollbar
    // fading after scrolling) need the steps between.
    for (int i = 0; i < 1000 / kSettleStep; ++i)
        advance(kSettleStep);
}

void LvglStage::advance(std::uint32_t ms)
{
    checkThread();
    g_ms += ms;
    lv_timer_handler();
}

bool LvglStage::animating() const
{
    return lv_anim_count_running() > 0;
}

void LvglStage::press(Button button)
{
    Lvgl& l = *m_lvgl;
    switch (button)
    {
    case Button::Up:
        l.lastKey = LV_KEY_RIGHT;
        break;
    case Button::Down:
        l.lastKey = LV_KEY_LEFT;
        break;
    case Button::Left:
        l.lastKey = LV_KEY_ESC;
        break;
    case Button::Right:
    case Button::Center:
        l.lastKey = LV_KEY_ENTER;
        break;
    }
    l.keyDown = true;
    l.keySeen = false;
}

void LvglStage::release()
{
    m_lvgl->keyDown = false;
}

std::vector<LvglStage::Event> LvglStage::takeEvents()
{
    return std::exchange(m_lvgl->events, {});
}

std::uint32_t LvglStage::clock()
{
    return g_ms;
}

const Frame& LvglStage::frame()
{
    checkThread();
    Lvgl& l = *m_lvgl;
    lv_refr_now(l.display);
    if (l.drawn || m_frame.pixels.empty())
    {
        l.drawn = false;
        m_frame.width = scene::kScreenWidth;
        m_frame.height = scene::kScreenHeight;
        m_frame.pixels.resize(static_cast<std::size_t>(m_frame.width) * m_frame.height);
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(l.buffer.data());
        for (int y = 0; y < m_frame.height; ++y)
        {
            const auto* row = reinterpret_cast<const std::uint16_t*>(bytes + static_cast<std::size_t>(y) * l.stride);
            std::copy(row, row + m_frame.width, m_frame.pixels.begin() + static_cast<std::ptrdiff_t>(y) * m_frame.width);
        }
    }
    return m_frame;
}

std::uint32_t Frame::argb(int x, int y) const
{
    const std::uint16_t p = pixels[static_cast<std::size_t>(y) * width + x];
    const std::uint32_t r = (p >> 11) & 0x1F;
    const std::uint32_t g = (p >> 5) & 0x3F;
    const std::uint32_t b = p & 0x1F;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

std::vector<std::uint32_t> Frame::argb() const
{
    std::vector<std::uint32_t> out(pixels.size());
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            out[static_cast<std::size_t>(y) * width + x] = argb(x, y);
    return out;
}

// ── Lvgl ─────────────────────────────────────────────────────────────────────────────────────

namespace
{

/// What the firmware's encoder does without a key pressed (ports/b2op/hub/Lcd.cpp): follow the
/// default group and focus its first widget when none is.
void readButtons(lv_indev_t* indev, lv_indev_data_t* data)
{
    auto* l = static_cast<LvglStage::Lvgl*>(lv_indev_get_user_data(indev));
    lv_group_t* g = l->group ? l->group : l->base;
    if (lv_indev_get_group(indev) != g)
        lv_indev_set_group(indev, g);
    if (g && !lv_group_get_focused(g) && lv_group_get_obj_count(g) > 0)
        lv_group_focus_next(g);
    // A press lasts at least one read, also a quick one.
    if (l->keyDown || !l->keySeen)
    {
        if (l->lastKey == LV_KEY_ESC && g && lv_group_get_editing(g))
            lv_group_set_editing(g, false);
        data->key = l->lastKey;
        data->state = LV_INDEV_STATE_PRESSED;
        l->keySeen = true;
        return;
    }
    data->key = l->lastKey;
    data->state = LV_INDEV_STATE_RELEASED;
}

} // namespace

void LvglStage::Lvgl::createInput()
{
    indev = lv_indev_create();
    lv_indev_set_display(indev, display);
    lv_indev_set_type(indev, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_user_data(indev, this);
    lv_indev_set_read_cb(indev, readButtons);
}

void LvglStage::Lvgl::clear()
{
    if (root)
        lv_obj_delete(root);
    root = nullptr;
    // Widgets made before (without a root) go too: the screen is ours alone.
    lv_obj_clean(lv_display_get_screen_active(display));
    if (indev)
        lv_indev_set_group(indev, nullptr);
    if (group)
        lv_group_delete(group);
    if (base)
        lv_group_delete(base);
    group = nullptr;
    base = nullptr;
    points.clear();
    fills.clear();
    images.clear();
    qrBoxes.clear();
    sources.clear();
    events.clear();
    keyDown = false;
    keySeen = true;
}

} // namespace b2op::preview
