// The scene on LVGL, call for call as the generated Python (src/scene/Codegen.cpp) builds it.
// Keep the two in step: tests compare this with pictures the hub took of that Python.
//
// Where the Python would fail on the hub (a font it lacks, an unknown symbol, a value of the
// wrong type), the call is left out and the problem reported, so LVGL never gets a bad value.

#include "SceneBuilder.h"

#include "scene/Geometry.h"

#include "base/JsValue.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace b2op::preview
{

namespace
{

using scene::Json;
using scene::SceneDoc;
using scene::SceneWidget;

/// Coordinates LVGL can take without overflowing.
constexpr double kCoordLimit = 100000;

std::int32_t toInt(double v)
{
    if (!std::isfinite(v))
        return 0;
    return static_cast<std::int32_t>(std::clamp(v, -kCoordLimit, kCoordLimit));
}

/// num(): the rounded value, or the fallback.
std::int32_t num(const Json& v, double fallback)
{
    return toInt(scene::roundedOr(v, fallback));
}

/// A style width or radius: LVGL's masks fail when negative or far beyond the screen's size.
std::int32_t styleNum(const Json& v, double fallback)
{
    return std::clamp(num(v, fallback), 0, 1000);
}

/// Letter and line spacing, which may be negative.
std::int32_t spaceNum(const Json& v, double fallback)
{
    return std::clamp(num(v, fallback), -1000, 1000);
}

std::int32_t num(double v, double fallback)
{
    return toInt(scene::jsRound(std::isfinite(v) ? v : fallback));
}

/// An index as MicroPython hands it to a uint32_t parameter (negative numbers wrap).
std::uint32_t index(const Json& v, double fallback)
{
    const double n = scene::roundedOr(v, fallback);
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(std::clamp(n, -2147483648.0, 4294967295.0)));
}

lv_color_t color(const Json& c, std::string_view fallback = "0x000000")
{
    return lv_color_hex(static_cast<std::uint32_t>(std::stoul(scene::hexColor(c, fallback).substr(2), nullptr, 16)));
}

/// str(value) for texts: strings as they are, numbers as JavaScript writes them.
std::string text(const Json& v)
{
    return v.is_null() ? std::string() : base::jsString(v);
}

const std::map<std::string, const char*, std::less<>>& symbols()
{
#define B2OP_SYMBOL(name) {#name, LV_SYMBOL_##name}
    static const std::map<std::string, const char*, std::less<>> map = {
        B2OP_SYMBOL(BULLET), B2OP_SYMBOL(AUDIO), B2OP_SYMBOL(VIDEO), B2OP_SYMBOL(LIST), B2OP_SYMBOL(OK), B2OP_SYMBOL(CLOSE),
        B2OP_SYMBOL(POWER), B2OP_SYMBOL(SETTINGS), B2OP_SYMBOL(HOME), B2OP_SYMBOL(DOWNLOAD), B2OP_SYMBOL(DRIVE),
        B2OP_SYMBOL(REFRESH), B2OP_SYMBOL(MUTE), B2OP_SYMBOL(VOLUME_MID), B2OP_SYMBOL(VOLUME_MAX), B2OP_SYMBOL(IMAGE),
        B2OP_SYMBOL(TINT), B2OP_SYMBOL(PREV), B2OP_SYMBOL(PLAY), B2OP_SYMBOL(PAUSE), B2OP_SYMBOL(STOP), B2OP_SYMBOL(NEXT),
        B2OP_SYMBOL(EJECT), B2OP_SYMBOL(LEFT), B2OP_SYMBOL(RIGHT), B2OP_SYMBOL(PLUS), B2OP_SYMBOL(MINUS),
        B2OP_SYMBOL(EYE_OPEN), B2OP_SYMBOL(EYE_CLOSE), B2OP_SYMBOL(WARNING), B2OP_SYMBOL(SHUFFLE), B2OP_SYMBOL(UP),
        B2OP_SYMBOL(DOWN), B2OP_SYMBOL(LOOP), B2OP_SYMBOL(DIRECTORY), B2OP_SYMBOL(UPLOAD), B2OP_SYMBOL(CALL),
        B2OP_SYMBOL(CUT), B2OP_SYMBOL(COPY), B2OP_SYMBOL(SAVE), B2OP_SYMBOL(BARS), B2OP_SYMBOL(ENVELOPE),
        B2OP_SYMBOL(CHARGE), B2OP_SYMBOL(PASTE), B2OP_SYMBOL(BELL), B2OP_SYMBOL(KEYBOARD), B2OP_SYMBOL(GPS),
        B2OP_SYMBOL(FILE), B2OP_SYMBOL(WIFI), B2OP_SYMBOL(BATTERY_FULL), B2OP_SYMBOL(BATTERY_3), B2OP_SYMBOL(BATTERY_2),
        B2OP_SYMBOL(BATTERY_1), B2OP_SYMBOL(BATTERY_EMPTY), B2OP_SYMBOL(USB), B2OP_SYMBOL(BLUETOOTH), B2OP_SYMBOL(TRASH),
        B2OP_SYMBOL(EDIT), B2OP_SYMBOL(BACKSPACE), B2OP_SYMBOL(SD_CARD), B2OP_SYMBOL(NEW_LINE), B2OP_SYMBOL(DUMMY),
    };
#undef B2OP_SYMBOL
    return map;
}

const lv_font_t* font(const Json& size)
{
    if (!size.is_number())
        return nullptr;
    const double n = size.get<double>();
    if (n == 14)
        return &lv_font_montserrat_14;
    if (n == 16)
        return &lv_font_montserrat_16;
    if (n == 24)
        return &lv_font_montserrat_24;
    return nullptr;
}

void fillTriangles(lv_event_t* e)
{
    const auto* fill = static_cast<const Fill*>(lv_event_get_user_data(e));
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = fill->color;
    d.opa = LV_OPA_COVER;
    lv_layer_t* layer = lv_event_get_layer(e);
    const auto& t = fill->triangles;
    for (std::size_t i = 0; i + 5 < t.size(); i += 6)
    {
        d.p[0] = {a.x1 + t[i], a.y1 + t[i + 1]};
        d.p[1] = {a.x1 + t[i + 2], a.y1 + t[i + 3]};
        d.p[2] = {a.x1 + t[i + 4], a.y1 + t[i + 5]};
        lv_draw_triangle(layer, &d);
    }
}

/// _emit() of the generated module: the widget's name and what cb gets, as Python writes it.
void emitEvent(lv_event_t* e)
{
    auto* src = static_cast<EventSource*>(lv_event_get_user_data(e));
    lv_obj_t* o = lv_event_get_target_obj(e);
    const auto quoted = [](const std::string& t) { return base::jsonQuote(t); };
    std::string args;
    char text[256] = {};
    if (src->kind == "list")
        args = std::to_string(src->index) + ", " + quoted(src->text);
    else if (src->kind == "roller")
    {
        lv_roller_get_selected_str(o, text, sizeof text);
        args = std::to_string(lv_roller_get_selected(o)) + ", " + quoted(text);
    }
    else if (src->kind == "dropdown")
    {
        lv_dropdown_get_selected_str(o, text, sizeof text);
        args = std::to_string(lv_dropdown_get_selected(o)) + ", " + quoted(text);
    }
    else if (src->kind == "slider")
        args = std::to_string(lv_slider_get_value(o));
    else if (src->kind == "checkbox" || src->kind == "switch")
        args = lv_obj_has_state(o, LV_STATE_CHECKED) ? "True" : "False";
    else if (src->kind == "tabview")
    {
        const std::uint32_t i = lv_tabview_get_tab_active(o);
        args = std::to_string(i) + ", " + quoted(i < src->items.size() ? src->items[i] : std::string());
    }
    src->lvgl->events.push_back({src->name, args});
}

class Builder
{
public:
    Builder(LvglStage::Lvgl& lvgl, const SceneDoc& doc, const ImageLoader& images) : m_l(lvgl), m_doc(doc), m_images(images) {}

    std::vector<base::Error> run()
    {
        m_l.clear();
        // The firmware's base group is the default while a module is imported: widgets that join
        // the default group by themselves (arcs, text areas, …) go there, not into the scene's.
        m_l.base = lv_group_create();
        lv_group_set_default(m_l.base);

        lv_obj_t* root = lv_obj_create(lv_display_get_screen_active(m_l.display));
        m_l.root = root;
        lv_obj_set_pos(root, 0, 0);
        lv_obj_set_size(root, scene::kScreenWidth, scene::kScreenHeight);
        lv_obj_set_style_bg_color(root, color(Json(m_doc.bg)), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(root, 0, 0);
        lv_obj_set_style_radius(root, 0, 0);
        lv_obj_set_style_pad_all(root, 0, 0);
        lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
        m_l.group = lv_group_create();

        for (const SceneWidget* w : scene::creationOrder(m_doc))
            if (scene::isKnownKind(w->kind()))
                widget(*w);

        show();
        return std::move(m_problems);
    }

private:
    LvglStage::Lvgl& m_l;
    const SceneDoc& m_doc;
    const ImageLoader& m_images;
    std::vector<base::Error> m_problems;
    /// Module globals by name: what `parentExpr()` refers to.
    std::map<std::string, lv_obj_t*, std::less<>> m_objects;
    std::map<std::string, std::vector<lv_obj_t*>, std::less<>> m_tabs;

    void emitOn(lv_obj_t* o, const SceneWidget& w, lv_event_code_t code, int index = 0, std::string text = {}, std::vector<std::string> items = {})
    {
        EventSource& src = m_l.sources.emplace_back(EventSource{&m_l, w.name(), w.kind(), index, std::move(text), std::move(items)});
        lv_obj_add_event_cb(o, emitEvent, code, &src);
    }

    void problem(std::string key, const std::string& widget, std::string value = {})
    {
        m_problems.push_back(base::Error{"desktop.scene.problems." + key, widget + " " + value, {{"widget", widget}, {"value", value}}});
    }

    /// show(): hide everything else, give the scene the button focus.
    void show()
    {
        lv_obj_t* screen = lv_display_get_screen_active(m_l.display);
        for (std::uint32_t i = 0; i < lv_obj_get_child_count(screen); ++i)
            lv_obj_add_flag(lv_obj_get_child(screen, static_cast<std::int32_t>(i)), LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(m_l.root, LV_OBJ_FLAG_HIDDEN);
        lv_group_set_default(m_l.group);
        if (lv_group_get_focused(m_l.group) == nullptr)
            lv_group_focus_next(m_l.group);
    }

    lv_obj_t* parentOf(const SceneWidget& w)
    {
        const auto parent = w.parent();
        const SceneWidget* p = parent ? m_doc.find(*parent) : nullptr;
        if (!p)
            return m_l.root;
        if (p->kind() == "tabview")
        {
            const auto tabs = m_tabs.find(p->name());
            if (tabs == m_tabs.end() || tabs->second.empty())
                return m_l.root;
            const Json& tab = w.at("tab");
            const double t = tab.is_null() ? 0 : (tab.is_number() ? tab.get<double>() : NAN);
            if (std::isnan(t))
            {
                problem("tab", w.name());
                return m_l.root;
            }
            const double n = static_cast<double>(tabs->second.size());
            return tabs->second[static_cast<std::size_t>(std::min(std::max(0.0, t), n - 1))];
        }
        const auto it = m_objects.find(p->name());
        return it == m_objects.end() ? m_l.root : it->second;
    }

    void widget(const SceneWidget& w)
    {
        const std::string kind = w.kind();
        const std::string name = w.name();
        lv_obj_t* parent = parentOf(w);
        const std::optional<scene::Box> crop = scene::effectiveCrop(w);
        if (crop)
        {
            lv_obj_t* c = lv_obj_create(parent);
            lv_obj_set_pos(c, num(w.x() + crop->x, 0), num(w.y() + crop->y, 0));
            lv_obj_set_size(c, toInt(crop->w), toInt(crop->h));
            lv_obj_set_style_pad_all(c, 0, 0);
            lv_obj_set_style_border_width(c, 0, 0);
            lv_obj_set_style_radius(c, 0, 0);
            lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
            lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
            m_objects[name + "_clip"] = c;
            parent = c;
        }
        const std::optional<scene::Stretch> stretch = scene::arcStretch(w);
        const double angle = scene::widgetAngle(w);
        const bool turned = angle != 0 && !std::isnan(angle);
        const scene::Vec shift = stretch && turned && !crop ? scene::Vec{(w.w() - stretch->s) / 2, (w.h() - stretch->s) / 2} : scene::Vec{0, 0};

        lv_obj_t* o = create(kind, parent);
        if (!o)
            return;
        m_objects[name] = o;

        const auto pos = [&] {
            if (crop)
                lv_obj_set_pos(o, toInt(-crop->x), toInt(-crop->y));
            else
                lv_obj_set_pos(o, num(w.x() + shift.x, 0), num(w.y() + shift.y, 0));
        };
        const auto size = [&] { lv_obj_set_size(o, num(w.at("w"), 10), num(w.at("h"), 10)); };
        const auto bg = [&] {
            if (w.truthy("bg"))
            {
                lv_obj_set_style_bg_color(o, color(w.at("bg")), 0);
                lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            }
        };
        const auto box = [&] {
            if (w.has("border"))
                lv_obj_set_style_border_width(o, styleNum(w.at("border"), 0), 0);
            if (w.truthy("borderColor"))
                lv_obj_set_style_border_color(o, color(w.at("borderColor")), 0);
            if (w.has("radius"))
                lv_obj_set_style_radius(o, styleNum(w.at("radius"), 0), 0);
        };
        const auto textStyle = [&] {
            const Json& f = w.at("font");
            if (w.truthy("font") && !(f.is_number() && f.get<double>() == 14))
            {
                if (const lv_font_t* lf = font(f))
                    lv_obj_set_style_text_font(o, lf, 0);
                else
                {
                    m_problems.push_back(base::Error{"desktop.scene.problems.font", name, {{"widget", name}, {"size", text(f)}}});
                }
            }
            if (w.truthy("align") && w.at("align") != "left")
            {
                const std::string a = text(w.at("align"));
                if (a == "center")
                    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
                else if (a == "right")
                    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_RIGHT, 0);
                else if (a == "auto")
                    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_AUTO, 0);
                else
                    problem("align", name, a);
            }
            if (w.truthy("letterSpace"))
                lv_obj_set_style_text_letter_space(o, spaceNum(w.at("letterSpace"), 0), 0);
            if (w.truthy("lineSpace"))
                lv_obj_set_style_text_line_space(o, spaceNum(w.at("lineSpace"), 0), 0);
        };
        const auto arcSize = [&] {
            if (!stretch)
            {
                size();
                return;
            }
            lv_obj_set_size(o, toInt(stretch->s), toInt(stretch->s));
            // A scale of 0 makes LVGL lose a layer each frame.
            if (stretch->sx != 256)
                lv_obj_set_style_transform_scale_x(o, std::clamp(toInt(stretch->sx), 1, 256 * 1000), 0);
            if (stretch->sy != 256)
                lv_obj_set_style_transform_scale_y(o, std::clamp(toInt(stretch->sy), 1, 256 * 1000), 0);
        };
        const auto arcShape = [&] {
            if (w.has("startAngle") || w.has("endAngle"))
                lv_arc_set_bg_angles(o, num(w.at("startAngle"), 135), num(w.at("endAngle"), 45));
            if (w.truthy("rotation"))
                lv_arc_set_rotation(o, num(w.at("rotation"), 0));
            lv_obj_remove_style(o, nullptr, LV_PART_KNOB);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        };
        const auto textColor = [&] {
            if (w.truthy("color"))
                lv_obj_set_style_text_color(o, color(w.at("color")), 0);
        };
        const auto focus = [&] { lv_group_add_obj(m_l.group, o); };
        const auto indicator = [&] {
            if (w.truthy("color"))
                lv_obj_set_style_bg_color(o, color(w.at("color")), LV_PART_INDICATOR);
        };
        const auto textOf = [&] { return w.has("text") && !w.at("text").is_null() ? text(w.at("text")) : std::string(); };
        const auto options = [&] {
            const std::vector<std::string> items = w.strings("items");
            std::string out;
            for (std::size_t i = 0; i < items.size(); ++i)
                out += (i ? "\n" : "") + items[i];
            return out;
        };

        if (kind == "label")
        {
            pos();
            size();
            lv_label_set_text(o, textOf().c_str());
            if (w.truthy("longMode") && w.at("longMode") != "wrap")
            {
                const std::string mode = text(w.at("longMode"));
                const auto it = std::ranges::find(scene::kLongModes, mode);
                if (it == scene::kLongModes.end())
                    problem("longMode", name, mode);
                else
                    lv_label_set_long_mode(o, static_cast<lv_label_long_mode_t>(it - scene::kLongModes.begin()));
            }
            textColor();
            textStyle();
            bg();
            box();
        }
        else if (kind == "panel")
        {
            pos();
            size();
            lv_obj_set_style_pad_all(o, 0, 0);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
            bg();
            box();
            textColor();
            textStyle();
        }
        else if (kind == "line")
        {
            const std::vector<scene::Point> lp = scene::linePoints(w);
            auto& pts = m_l.points.emplace_back();
            for (const scene::Point& p : lp)
                pts.push_back({num(p[0], 0), num(p[1], 0)});
            pos();
            lv_line_set_points(o, pts.data(), static_cast<std::uint32_t>(pts.size()));
            lv_obj_set_style_line_width(o, styleNum(w.at("width"), 2), 0);
            if (w.truthy("color"))
                lv_obj_set_style_line_color(o, color(w.at("color")), 0);
            lv_obj_set_style_line_rounded(o, w.at("rounded") != false, 0);
            if (w.truthy("dashWidth") && w.truthy("dashGap"))
            {
                lv_obj_set_style_line_dash_width(o, styleNum(w.at("dashWidth"), 0), 0);
                lv_obj_set_style_line_dash_gap(o, styleNum(w.at("dashGap"), 0), 0);
            }
            if (w.truthy("closed") && w.truthy("bg"))
            {
                Fill& fill = m_l.fills.emplace_back();
                for (double t : scene::triangulate(lp))
                    fill.triangles.push_back(toInt(t));
                fill.color = color(w.at("bg"));
                lv_obj_add_event_cb(o, fillTriangles, LV_EVENT_DRAW_MAIN_BEGIN, &fill);
            }
        }
        else if (kind == "bar")
        {
            pos();
            size();
            lv_bar_set_range(o, num(w.at("min"), 0), num(w.at("max"), 100));
            if (w.at("barMode") == "symmetrical")
                lv_bar_set_mode(o, LV_BAR_MODE_SYMMETRICAL);
            lv_bar_set_value(o, num(w.at("value"), 0), LV_ANIM_OFF);
            indicator();
            bg();
            box();
        }
        else if (kind == "arc")
        {
            pos();
            arcSize();
            arcShape();
            if (w.truthy("arcMode") && w.at("arcMode") != "normal")
            {
                const std::string mode = text(w.at("arcMode"));
                const auto it = std::ranges::find(scene::kArcModes, mode);
                if (it == scene::kArcModes.end())
                    problem("arcMode", name, mode);
                else
                    lv_arc_set_mode(o, static_cast<lv_arc_mode_t>(it - scene::kArcModes.begin()));
            }
            lv_arc_set_range(o, num(w.at("min"), 0), num(w.at("max"), 100));
            lv_arc_set_value(o, num(w.at("value"), 0));
            if (w.has("width"))
            {
                lv_obj_set_style_arc_width(o, styleNum(w.at("width"), 6), 0);
                lv_obj_set_style_arc_width(o, styleNum(w.at("width"), 6), LV_PART_INDICATOR);
            }
            if (w.has("rounded"))
            {
                lv_obj_set_style_arc_rounded(o, w.truthy("rounded"), 0);
                lv_obj_set_style_arc_rounded(o, w.truthy("rounded"), LV_PART_INDICATOR);
            }
            if (w.truthy("bg"))
                lv_obj_set_style_arc_color(o, color(w.at("bg")), 0);
            if (w.truthy("color"))
                lv_obj_set_style_arc_color(o, color(w.at("color")), LV_PART_INDICATOR);
            textColor();
            textStyle();
        }
        else if (kind == "arcline")
        {
            pos();
            arcSize();
            arcShape();
            lv_obj_set_style_arc_opa(o, LV_OPA_TRANSP, LV_PART_INDICATOR);
            lv_obj_set_style_arc_width(o, styleNum(w.at("width"), 3), 0);
            lv_obj_set_style_arc_rounded(o, w.at("rounded") != false, 0);
            lv_obj_set_style_arc_color(o, color(w.at("color"), "0xFFFFFF"), 0);
        }
        else if (kind == "rect" || kind == "ellipse")
        {
            pos();
            size();
            lv_obj_set_style_pad_all(o, 0, 0);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
            if (w.truthy("bg"))
                bg();
            else
                lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(o, styleNum(w.at("border"), 0), 0);
            if (w.truthy("borderColor"))
                lv_obj_set_style_border_color(o, color(w.at("borderColor")), 0);
            lv_obj_set_style_radius(o, kind == "ellipse" ? LV_RADIUS_CIRCLE : styleNum(w.at("radius"), 0), 0);
        }
        else if (kind == "led")
        {
            pos();
            size();
            lv_led_set_color(o, color(w.at("color"), "0xFF0000"));
            if (w.at("checked") == false)
                lv_led_off(o);
            else
                lv_led_on(o);
        }
        else if (kind == "spinner")
        {
            pos();
            size();
            if (w.has("spinTime") || w.has("spinArc"))
                lv_spinner_set_anim_params(o, static_cast<std::uint32_t>(std::clamp(num(w.at("spinTime"), 1000), 1, 3600000)),
                                           static_cast<std::uint32_t>(std::clamp(num(w.at("spinArc"), 200), 0, 360)));
            if (w.has("width"))
            {
                lv_obj_set_style_arc_width(o, styleNum(w.at("width"), 12), 0);
                lv_obj_set_style_arc_width(o, styleNum(w.at("width"), 12), LV_PART_INDICATOR);
            }
            if (w.truthy("bg"))
                lv_obj_set_style_arc_color(o, color(w.at("bg")), 0);
            if (w.truthy("color"))
                lv_obj_set_style_arc_color(o, color(w.at("color")), LV_PART_INDICATOR);
        }
        else if (kind == "image")
        {
            pos();
            size();
            const std::string src = w.has("src") && !w.at("src").is_null() ? text(w.at("src")) : std::string();
            std::optional<std::vector<std::uint8_t>> bytes;
            if (m_images && !src.empty())
                bytes = m_images(src);
            if (bytes)
            {
                Image& img = m_l.images.emplace_back();
                img.bytes = std::move(*bytes);
                img.dsc.data_size = static_cast<std::uint32_t>(img.bytes.size());
                img.dsc.data = img.bytes.data();
                lv_image_set_src(o, &img.dsc);
                lv_image_set_inner_align(o, LV_IMAGE_ALIGN_STRETCH);
            }
            else
                m_problems.push_back(base::Error{"desktop.scene.problems.imageMissing", "scene: image not found: " + src, {{"src", src}}});
            bg();
            box();
        }
        else if (kind == "qrcode")
        {
            pos();
            lv_qrcode_set_dark_color(o, color(w.at("color"), "0x000000"));
            lv_qrcode_set_light_color(o, color(w.at("bg"), "0xFFFFFF"));
            setQr(o, num(std::min(w.w(), w.h()), 64), textOf());
        }
        else if (kind == "chart")
        {
            const std::vector<Json> values = scene::chartStartValues(w);
            pos();
            size();
            if (w.at("chartType") == "bar")
                lv_chart_set_type(o, LV_CHART_TYPE_BAR);
            lv_chart_set_point_count(o, static_cast<std::uint32_t>(std::clamp(scene::chartPointCount(w), 0.0, 10000.0)));
            lv_chart_set_axis_range(o, LV_CHART_AXIS_PRIMARY_Y, num(w.at("min"), 0), num(w.at("max"), 100));
            lv_chart_series_t* series = lv_chart_add_series(o, color(w.at("color"), "0x2196F3"), LV_CHART_AXIS_PRIMARY_Y);
            for (const Json& v : values)
                lv_chart_set_next_value(o, series, num(v, 0));
            bg();
            box();
        }
        else if (kind == "scale")
        {
            pos();
            size();
            lv_scale_set_range(o, num(w.at("min"), 0), num(w.at("max"), 100));
            lv_scale_set_total_tick_count(o, static_cast<std::uint32_t>(std::clamp(num(w.at("ticks"), 11), 0, 1000)));
            lv_scale_set_major_tick_every(o, static_cast<std::uint32_t>(std::clamp(num(w.at("majorEvery"), 5), 0, 1000)));
            lv_scale_set_label_show(o, true);
            textColor();
            textStyle();
            if (w.truthy("color"))
            {
                lv_obj_set_style_line_color(o, color(w.at("color")), 0);
                lv_obj_set_style_line_color(o, color(w.at("color")), LV_PART_ITEMS);
                lv_obj_set_style_line_color(o, color(w.at("color")), LV_PART_INDICATOR);
            }
        }
        else if (kind == "table")
        {
            const Json cells = w.at("cells").is_array() ? w.at("cells") : Json::array();
            std::size_t cols = 1;
            bool rows = true;
            for (const Json& row : cells)
            {
                if (!row.is_array())
                    rows = false;
                else
                    cols = std::max(cols, row.size());
            }
            pos();
            size();
            if (!rows)
            {
                problem("tableRows", name);
                return;
            }
            lv_table_set_row_count(o, static_cast<std::uint32_t>(cells.size()));
            lv_table_set_column_count(o, static_cast<std::uint32_t>(cols));
            for (std::size_t c = 0; c < cols; ++c)
                lv_table_set_column_width(o, static_cast<std::uint32_t>(c), toInt(std::floor((w.w() - 2) / static_cast<double>(cols))));
            lv_obj_set_style_pad_all(o, 2, LV_PART_ITEMS);
            for (std::size_t r = 0; r < cells.size(); ++r)
                for (std::size_t c = 0; c < cells[r].size(); ++c)
                    lv_table_set_cell_value(o, static_cast<std::uint32_t>(r), static_cast<std::uint32_t>(c), text(cells[r][c]).c_str());
            textColor();
            textStyle();
            bg();
            box();
        }
        else if (kind == "textarea")
        {
            pos();
            size();
            lv_textarea_set_text(o, textOf().c_str());
            lv_obj_set_style_pad_all(o, 2, 0);
            textColor();
            textStyle();
            bg();
            box();
        }
        else if (kind == "button")
        {
            pos();
            size();
            lv_obj_set_style_pad_all(o, 0, 0);
            lv_obj_t* label = lv_label_create(o);
            m_objects[name + "_label"] = label;
            lv_label_set_text(label, textOf().c_str());
            lv_obj_center(label);
            if (w.truthy("color"))
                lv_obj_set_style_text_color(label, color(w.at("color")), 0);
            textStyle();
            bg();
            box();
            emitOn(o, w, LV_EVENT_CLICKED);
            focus();
        }
        else if (kind == "list")
        {
            pos();
            size();
            lv_obj_set_style_pad_all(o, 2, 0);
            lv_obj_set_style_pad_row(o, 0, 0);
            textColor();
            textStyle();
            bg();
            box();
            fillList(o, w);
        }
        else if (kind == "roller")
        {
            pos();
            size();
            lv_roller_set_options(o, options().c_str(), LV_ROLLER_MODE_NORMAL);
            lv_roller_set_selected(o, index(w.at("value"), 0), LV_ANIM_OFF);
            if (w.truthy("color"))
                lv_obj_set_style_bg_color(o, color(w.at("color")), LV_PART_SELECTED);
            textStyle();
            bg();
            box();
            emitOn(o, w, LV_EVENT_VALUE_CHANGED);
            focus();
        }
        else if (kind == "dropdown")
        {
            pos();
            size();
            lv_dropdown_set_options(o, options().c_str());
            lv_dropdown_set_selected(o, index(w.at("value"), 0));
            lv_obj_set_style_pad_ver(o, 2, 0);
            textColor();
            textStyle();
            bg();
            box();
            emitOn(o, w, LV_EVENT_VALUE_CHANGED);
            focus();
        }
        else if (kind == "slider")
        {
            pos();
            size();
            lv_slider_set_range(o, num(w.at("min"), 0), num(w.at("max"), 100));
            if (w.at("barMode") == "symmetrical")
                lv_slider_set_mode(o, LV_SLIDER_MODE_SYMMETRICAL);
            lv_slider_set_value(o, num(w.at("value"), 0), LV_ANIM_OFF);
            if (w.truthy("color"))
            {
                indicator();
                lv_obj_set_style_bg_color(o, color(w.at("color")), LV_PART_KNOB);
            }
            bg();
            box();
            emitOn(o, w, LV_EVENT_VALUE_CHANGED);
            focus();
        }
        else if (kind == "checkbox")
        {
            pos();
            size();
            lv_checkbox_set_text(o, textOf().c_str());
            if (w.truthy("checked"))
                lv_obj_add_state(o, LV_STATE_CHECKED);
            textColor();
            textStyle();
            bg();
            box();
            emitOn(o, w, LV_EVENT_VALUE_CHANGED);
            focus();
        }
        else if (kind == "switch")
        {
            pos();
            size();
            if (w.truthy("checked"))
                lv_obj_add_state(o, LV_STATE_CHECKED);
            if (w.truthy("color"))
                lv_obj_set_style_bg_color(o, color(w.at("color")), static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | LV_STATE_CHECKED);
            bg();
            box();
            emitOn(o, w, LV_EVENT_VALUE_CHANGED);
            focus();
        }
        else if (kind == "scrollbox")
        {
            pos();
            size();
            lv_obj_set_style_pad_all(o, 0, 0);
            bg();
            box();
            textColor();
            textStyle();
            focus();
        }
        else if (kind == "tabview")
        {
            const Json& items = w.at("items");
            const Json tabs = items.is_array() && !items.empty() ? items : Json::array({"Tab"});
            pos();
            size();
            lv_tabview_set_tab_bar_size(o, num(w.at("barSize"), 20));
            auto& pages = m_tabs[name];
            for (const Json& t : tabs)
                pages.push_back(lv_tabview_add_tab(o, text(t).c_str()));
            for (lv_obj_t* page : pages)
                lv_obj_set_style_pad_all(page, 0, 0);
            lv_tabview_set_active(o, index(w.at("value"), 0), LV_ANIM_OFF);
            textColor();
            textStyle();
            bg();
            box();
            lv_obj_t* bar = lv_tabview_get_tab_bar(o);
            for (std::uint32_t i = 0; i < lv_obj_get_child_count(bar); ++i)
                lv_group_add_obj(m_l.group, lv_obj_get_child(bar, static_cast<std::int32_t>(i)));
            std::vector<std::string> names;
            for (const Json& t : tabs)
                names.push_back(text(t));
            emitOn(o, w, LV_EVENT_VALUE_CHANGED, 0, {}, std::move(names));
        }

        if (turned)
        {
            lv_obj_t* target = o;
            if (crop)
            {
                target = parent;
                lv_obj_set_style_transform_pivot_x(target, num(w.w() / 2 - crop->x, 0), 0);
                lv_obj_set_style_transform_pivot_y(target, num(w.h() / 2 - crop->y, 0), 0);
            }
            else if (stretch)
            {
                lv_obj_set_style_transform_pivot_x(target, num(stretch->s / 2, 0), 0);
                lv_obj_set_style_transform_pivot_y(target, num(stretch->s / 2, 0), 0);
            }
            else
            {
                lv_obj_set_style_transform_pivot_x(target, lv_pct(50), 0);
                lv_obj_set_style_transform_pivot_y(target, lv_pct(50), 0);
            }
            lv_obj_set_style_transform_rotation(target, toInt(angle * 10), 0);
        }
        if (w.has("opacity") && w.at("opacity").is_number() && *w.number("opacity") < 100)
            lv_obj_set_style_opa(o, static_cast<lv_opa_t>(std::clamp(scene::jsRound(std::max(0.0, *w.number("opacity")) * 255 / 100), 0.0, 255.0)), 0);
        if (w.truthy("hidden"))
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }

    static lv_obj_t* create(const std::string& kind, lv_obj_t* parent)
    {
        if (kind == "label")
            return lv_label_create(parent);
        if (kind == "panel" || kind == "rect" || kind == "ellipse" || kind == "scrollbox")
            return lv_obj_create(parent);
        if (kind == "line")
            return lv_line_create(parent);
        if (kind == "bar")
            return lv_bar_create(parent);
        if (kind == "arc" || kind == "arcline")
            return lv_arc_create(parent);
        if (kind == "led")
            return lv_led_create(parent);
        if (kind == "spinner")
            return lv_spinner_create(parent);
        if (kind == "image")
            return lv_image_create(parent);
        if (kind == "qrcode")
            return lv_qrcode_create(parent);
        if (kind == "chart")
            return lv_chart_create(parent);
        if (kind == "scale")
            return lv_scale_create(parent);
        if (kind == "table")
            return lv_table_create(parent);
        if (kind == "textarea")
            return lv_textarea_create(parent);
        if (kind == "button")
            return lv_button_create(parent);
        if (kind == "list")
            return lv_list_create(parent);
        if (kind == "roller")
            return lv_roller_create(parent);
        if (kind == "dropdown")
            return lv_dropdown_create(parent);
        if (kind == "slider")
            return lv_slider_create(parent);
        if (kind == "checkbox")
            return lv_checkbox_create(parent);
        if (kind == "switch")
            return lv_switch_create(parent);
        if (kind == "tabview")
            return lv_tabview_create(parent);
        return nullptr;
    }

    /// set_qr(): the widget sized to whole modules, as LVGL encodes the text.
    void setQr(lv_obj_t* qr, std::int32_t box, const std::string& data)
    {
        int v = 1;
        while (v < 40 && scene::kQrCapacityM[static_cast<std::size_t>(v - 1)] < static_cast<int>(data.size()))
            ++v;
        // Python's // rounds down, also for a negative box.
        const auto floorDiv = [](std::int32_t a, std::int32_t b) { return static_cast<std::int32_t>(std::floor(static_cast<double>(a) / b)); };
        const std::int32_t scale = std::max(1, floorDiv(box, 17 + 4 * v));
        while (v < 40 && (21 + 4 * v) * scale <= box)
            ++v;
        lv_qrcode_set_size(qr, (17 + 4 * v) * scale);
        lv_qrcode_update(qr, data.data(), static_cast<std::uint32_t>(data.size()));
    }

    /// _fill_list(): one button per item, with its icon.
    void fillList(lv_obj_t* list, const SceneWidget& w)
    {
        // As pyList() writes them: anything but a list is an empty one.
        const Json items = w.at("items").is_array() ? w.at("items") : Json::array();
        const Json& icons = w.at("icons");
        lv_obj_clean(list);
        for (std::size_t i = 0; i < items.size(); ++i)
        {
            const char* icon = nullptr;
            if (icons.is_array() && i < icons.size() && !icons[i].is_null() && icons[i] != "" && icons[i] != false && icons[i] != 0)
            {
                const auto it = symbols().find(text(icons[i]));
                if (it == symbols().end())
                    problem("symbol", w.name(), text(icons[i]));
                else
                    icon = it->second;
            }
            lv_obj_t* b = lv_list_add_button(list, icon, text(items[i]).c_str());
            lv_obj_set_style_pad_ver(b, 4, 0);
            lv_obj_set_style_pad_hor(b, 6, 0);
            lv_obj_add_flag(b, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
            emitOn(b, w, LV_EVENT_CLICKED, static_cast<int>(i), text(items[i]));
            lv_group_add_obj(m_l.group, b);
        }
    }
};

} // namespace

std::vector<base::Error> buildScene(LvglStage::Lvgl& lvgl, const SceneDoc& doc, const ImageLoader& images)
{
    return Builder(lvgl, doc, images).run();
}

} // namespace b2op::preview
