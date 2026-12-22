#include "scene/Codegen.h"

#include "scene/Geometry.h"

#include "base/JsValue.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace b2op::scene
{

namespace
{

const std::string kI = "    ";

/// A JSON value as a Python literal (JSON.stringify: strings quoted, the rest as written).
std::string pyValue(const Json& v)
{
    if (v.is_string())
        return base::jsonQuote(v.get<std::string>());
    if (v.is_number())
        return base::jsNumberToString(v.get<double>());
    return v.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string py(std::string_view s)
{
    return base::jsonQuote(s);
}

std::string pyList(const Json& items)
{
    std::string out = "[";
    if (items.is_array())
        for (std::size_t i = 0; i < items.size(); ++i)
            out += (i ? ", " : "") + pyValue(items[i]);
    return out + "]";
}

std::string str(double n)
{
    return base::jsNumberToString(n);
}

/// String(Math.round(Number.isFinite(n) ? n : d))
std::string num(std::optional<double> n, double d)
{
    return str(jsRound(n && std::isfinite(*n) ? *n : d));
}

std::string numOf(const Json& v, double d)
{
    return str(roundedOr(v, d));
}

std::string color(const Json& c, std::string_view fallback = "0x000000")
{
    return "lv.color_hex(" + hexColor(c, fallback) + ")";
}

std::string join(const std::vector<std::string>& parts, std::string_view separator)
{
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (i)
            out += separator;
        out += parts[i];
    }
    return out;
}

std::string upper(std::string s)
{
    for (char& c : s)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return s;
}

/// Python expression for the object a widget is created in.
std::string parentExpr(const SceneDoc& doc, const SceneWidget& w)
{
    const auto parent = w.parent();
    if (!parent)
        return "root";
    const SceneWidget* p = doc.find(*parent);
    if (!p)
        return "root";
    if (p->kind() == "tabview")
    {
        const Json& items = p->at("items");
        const double n = std::max(1.0, items.is_array() ? static_cast<double>(items.size()) : 1.0);
        const Json& tab = w.at("tab");
        const double t = tab.is_null() ? 0 : (tab.is_number() ? tab.get<double>() : NAN);
        return p->name() + "_tabs[" + str(std::min(std::max(0.0, t), n - 1)) + "]";
    }
    return p->name();
}

std::vector<std::string> widgetLines(const SceneDoc& doc, const SceneWidget& w)
{
    const std::string v = w.name();
    const std::string kind = w.kind();
    std::vector<std::string> out;
    const auto L = [&](std::string s) { out.push_back(std::move(s)); };
    const auto style = [&](const std::string& prop, const std::string& value, const std::string& sel = "0") {
        L(v + ".set_style_" + prop + "(" + value + ", " + sel + ")");
    };
    // Cropped arcs sit in a transparent container the size of the visible window.
    const std::optional<Box> crop = effectiveCrop(w);
    std::string parent = parentExpr(doc, w);
    if (crop)
    {
        const std::string c = v + "_clip";
        L("# " + v + " (cropped)");
        L(c + " = lv.obj(" + parent + ")");
        L(c + ".set_pos(" + num(w.x() + crop->x, 0) + ", " + num(w.y() + crop->y, 0) + ")");
        L(c + ".set_size(" + str(crop->w) + ", " + str(crop->h) + ")");
        for (const auto& [prop, val] : std::vector<std::pair<std::string, std::string>>{{"pad_all", "0"}, {"border_width", "0"}, {"radius", "0"}, {"bg_opa", "lv.OPA.TRANSP"}})
            L(c + ".set_style_" + prop + "(" + val + ", 0)");
        L(c + ".remove_flag(lv.obj.FLAG.SCROLLABLE)");
        L(c + ".remove_flag(lv.obj.FLAG.CLICKABLE)");
        parent = c;
    }
    const std::optional<Stretch> stretch = arcStretch(w);
    const double angle = widgetAngle(w);
    const bool turned = angle != 0 && !std::isnan(angle);
    const Vec shift = stretch && turned && !crop ? Vec{(w.w() - stretch->s) / 2, (w.h() - stretch->s) / 2} : Vec{0, 0};
    const auto pos = [&] {
        if (crop)
            L(v + ".set_pos(" + str(-crop->x) + ", " + str(-crop->y) + ")");
        else
            L(v + ".set_pos(" + num(w.x() + shift.x, 0) + ", " + num(w.y() + shift.y, 0) + ")");
    };
    const auto size = [&] { L(v + ".set_size(" + numOf(w.at("w"), 10) + ", " + numOf(w.at("h"), 10) + ")"); };
    const auto bg = [&] {
        if (w.truthy("bg"))
        {
            style("bg_color", color(w.at("bg")));
            style("bg_opa", "lv.OPA.COVER");
        }
    };
    const auto box = [&] {
        if (w.has("border"))
            style("border_width", numOf(w.at("border"), 0));
        if (w.truthy("borderColor"))
            style("border_color", color(w.at("borderColor")));
        if (w.has("radius"))
            style("radius", numOf(w.at("radius"), 0));
    };
    const auto text = [&] {
        const Json& font = w.at("font");
        if (w.truthy("font") && !(font.is_number() && font.get<double>() == 14))
            style("text_font", "lv.font_montserrat_" + base::jsString(font));
        if (w.truthy("align") && w.at("align") != "left")
            style("text_align", "lv.TEXT_ALIGN." + upper(base::jsString(w.at("align"))));
        if (w.truthy("letterSpace"))
            style("text_letter_space", numOf(w.at("letterSpace"), 0));
        if (w.truthy("lineSpace"))
            style("text_line_space", numOf(w.at("lineSpace"), 0));
    };
    const auto arcSize = [&] {
        if (!stretch)
        {
            size();
            return;
        }
        L(v + ".set_size(" + str(stretch->s) + ", " + str(stretch->s) + ")");
        if (stretch->sx != 256)
            style("transform_scale_x", str(stretch->sx));
        if (stretch->sy != 256)
            style("transform_scale_y", str(stretch->sy));
    };
    const auto arcShape = [&] {
        if (w.has("startAngle") || w.has("endAngle"))
            L(v + ".set_bg_angles(" + numOf(w.at("startAngle"), 135) + ", " + numOf(w.at("endAngle"), 45) + ")");
        if (w.truthy("rotation"))
            L(v + ".set_rotation(" + numOf(w.at("rotation"), 0) + ")");
        L(v + ".remove_style(None, lv.PART.KNOB)");
        L(v + ".remove_flag(lv.obj.FLAG.CLICKABLE)");
    };
    const auto shape = [&] {
        style("pad_all", "0");
        L(v + ".remove_flag(lv.obj.FLAG.SCROLLABLE)");
        L(v + ".remove_flag(lv.obj.FLAG.CLICKABLE)");
        if (w.truthy("bg"))
            bg();
        else
            style("bg_opa", "lv.OPA.TRANSP");
        style("border_width", numOf(w.at("border"), 0));
        if (w.truthy("borderColor"))
            style("border_color", color(w.at("borderColor")));
    };
    const auto textColor = [&] {
        if (w.truthy("color"))
            style("text_color", color(w.at("color")));
    };
    const auto focus = [&] { L("group.add_obj(" + v + ")"); };
    const auto range = [&] { L(v + ".set_range(" + numOf(w.at("min"), 0) + ", " + numOf(w.at("max"), 100) + ")"); };
    const auto indicator = [&] {
        if (w.truthy("color"))
            style("bg_color", color(w.at("color")), "lv.PART.INDICATOR");
    };
    const auto onValue = [&](const std::string& args) {
        L(v + ".add_event_cb(lambda e: _emit(" + py(v) + (args.empty() ? "" : ", " + args) + "), lv.EVENT.VALUE_CHANGED, None)");
    };
    const auto textOf = [&] { return w.has("text") && !w.at("text").is_null() ? pyValue(w.at("text")) : py(""); };
    const auto itemsJoined = [&] { return py(join(w.strings("items"), "\n")); };

    if (!crop)
        L("# " + v);
    if (kind == "label")
    {
        L(v + " = lv.label(" + parent + ")");
        pos();
        size();
        L(v + ".set_text(" + textOf() + ")");
        if (w.truthy("longMode") && w.at("longMode") != "wrap")
        {
            const std::string mode = base::jsString(w.at("longMode"));
            const auto it = std::ranges::find(kLongModes, mode);
            const long index = it == kLongModes.end() ? -1 : static_cast<long>(it - kLongModes.begin());
            L(v + ".set_long_mode(" + std::to_string(index) + ")  # " + mode);
        }
        textColor();
        text();
        bg();
        box();
    }
    else if (kind == "panel")
    {
        L(v + " = lv.obj(" + parent + ")");
        pos();
        size();
        style("pad_all", "0");
        L(v + ".remove_flag(lv.obj.FLAG.SCROLLABLE)");
        bg();
        box();
        textColor();
        text();
    }
    else if (kind == "line")
    {
        std::vector<std::string> pts;
        const std::vector<Point> lp = linePoints(w);
        for (const Point& p : lp)
            pts.push_back("{\"x\": " + num(p[0], 0) + ", \"y\": " + num(p[1], 0) + "}");
        L(v + "_points = [" + join(pts, ", ") + "]");
        L(v + " = lv.line(" + parent + ")");
        pos();
        L(v + ".set_points(" + v + "_points, " + std::to_string(pts.size()) + ")");
        style("line_width", numOf(w.at("width"), 2));
        if (w.truthy("color"))
            style("line_color", color(w.at("color")));
        style("line_rounded", w.at("rounded") == false ? "False" : "True");
        if (w.truthy("dashWidth") && w.truthy("dashGap"))
        {
            style("line_dash_width", numOf(w.at("dashWidth"), 0));
            style("line_dash_gap", numOf(w.at("dashGap"), 0));
        }
        if (w.truthy("closed") && w.truthy("bg"))
        {
            std::vector<std::string> tris;
            for (double t : triangulate(lp))
                tris.push_back(str(t));
            L(v + "_tris = (" + join(tris, ", ") + ")");
            L(v + ".add_event_cb(lambda e: _fill_tris(e, " + v + "_tris, " + color(w.at("bg")) + "), lv.EVENT.DRAW_MAIN_BEGIN, None)");
        }
    }
    else if (kind == "bar")
    {
        L(v + " = lv.bar(" + parent + ")");
        pos();
        size();
        range();
        if (w.at("barMode") == "symmetrical")
            L(v + ".set_mode(1)  # symmetrical");
        L(v + ".set_value(" + numOf(w.at("value"), 0) + ", False)");
        indicator();
        bg();
        box();
    }
    else if (kind == "arc")
    {
        L(v + " = lv.arc(" + parent + ")");
        pos();
        arcSize();
        arcShape();
        if (w.truthy("arcMode") && w.at("arcMode") != "normal")
        {
            const std::string mode = base::jsString(w.at("arcMode"));
            const auto it = std::ranges::find(kArcModes, mode);
            const long index = it == kArcModes.end() ? -1 : static_cast<long>(it - kArcModes.begin());
            L(v + ".set_mode(" + std::to_string(index) + ")  # " + mode);
        }
        range();
        L(v + ".set_value(" + numOf(w.at("value"), 0) + ")");
        if (w.has("width"))
        {
            style("arc_width", numOf(w.at("width"), 6));
            style("arc_width", numOf(w.at("width"), 6), "lv.PART.INDICATOR");
        }
        if (w.has("rounded"))
        {
            const std::string r = w.truthy("rounded") ? "True" : "False";
            style("arc_rounded", r);
            style("arc_rounded", r, "lv.PART.INDICATOR");
        }
        if (w.truthy("bg"))
            style("arc_color", color(w.at("bg")));
        if (w.truthy("color"))
            style("arc_color", color(w.at("color")), "lv.PART.INDICATOR");
        textColor();
        text();
    }
    else if (kind == "arcline")
    {
        L(v + " = lv.arc(" + parent + ")");
        pos();
        arcSize();
        arcShape();
        style("arc_opa", "lv.OPA.TRANSP", "lv.PART.INDICATOR");
        style("arc_width", numOf(w.at("width"), 3));
        style("arc_rounded", w.at("rounded") == false ? "False" : "True");
        style("arc_color", color(w.at("color"), "0xFFFFFF"));
    }
    else if (kind == "rect" || kind == "ellipse")
    {
        L(v + " = lv.obj(" + parent + ")");
        pos();
        size();
        shape();
        style("radius", kind == "ellipse" ? "lv.RADIUS_CIRCLE" : numOf(w.at("radius"), 0));
    }
    else if (kind == "led")
    {
        L(v + " = lv.led(" + parent + ")");
        pos();
        size();
        L(v + ".set_color(" + color(w.at("color"), "0xFF0000") + ")");
        L(w.at("checked") == false ? v + ".off()" : v + ".on()");
    }
    else if (kind == "spinner")
    {
        L(v + " = lv.spinner(" + parent + ")");
        pos();
        size();
        if (w.has("spinTime") || w.has("spinArc"))
            L(v + ".set_anim_params(" + numOf(w.at("spinTime"), 1000) + ", " + numOf(w.at("spinArc"), 200) + ")");
        if (w.has("width"))
        {
            style("arc_width", numOf(w.at("width"), 12));
            style("arc_width", numOf(w.at("width"), 12), "lv.PART.INDICATOR");
        }
        if (w.truthy("bg"))
            style("arc_color", color(w.at("bg")));
        if (w.truthy("color"))
            style("arc_color", color(w.at("color")), "lv.PART.INDICATOR");
    }
    else if (kind == "image")
    {
        L(v + " = lv.image(" + parent + ")");
        pos();
        size();
        const std::string src = w.has("src") && !w.at("src").is_null() ? base::jsString(w.at("src")) : std::string();
        const std::string path = src.starts_with('/') ? py(src) : "_DIR + " + py("/" + src);
        L(v + "_dsc = None");
        L("try:");
        L(kI + "with open(" + path + ", \"rb\") as _f:");
        L(kI + kI + "_data = _f.read()");
        L(kI + v + "_dsc = lv.image_dsc_t({\"data_size\": len(_data), \"data\": _data})");
        L(kI + v + ".set_src(" + v + "_dsc)");
        L(kI + v + ".set_inner_align(11)  # stretch: fill the widget (a no-op when the PNG already has its size)");
        L("except OSError:");
        L(kI + "print(" + py("scene: image not found: " + src) + ")");
        bg();
        box();
    }
    else if (kind == "qrcode")
    {
        L(v + " = lv.qrcode(" + parent + ")");
        pos();
        L(v + ".set_dark_color(" + color(w.at("color"), "0x000000") + ")");
        L(v + ".set_light_color(" + color(w.at("bg"), "0xFFFFFF") + ")");
        L("_qr[" + py(v) + "] = (" + v + ", " + num(std::min(w.w(), w.h()), 64) + ")");
        L("set_qr(" + py(v) + ", " + textOf() + ")");
    }
    else if (kind == "chart")
    {
        const std::vector<Json> values = chartStartValues(w);
        L(v + " = lv.chart(" + parent + ")");
        pos();
        size();
        if (w.at("chartType") == "bar")
            L(v + ".set_type(lv.chart.TYPE.BAR)");
        L(v + ".set_point_count(" + str(chartPointCount(w)) + ")");
        L(v + ".set_axis_range(lv.chart.AXIS.PRIMARY_Y, " + numOf(w.at("min"), 0) + ", " + numOf(w.at("max"), 100) + ")");
        L(v + "_series = " + v + ".add_series(" + color(w.at("color"), "0x2196F3") + ", lv.chart.AXIS.PRIMARY_Y)");
        if (!values.empty())
        {
            std::vector<std::string> parts;
            for (const Json& x : values)
                parts.push_back(numOf(x, 0));
            L("for _v in [" + join(parts, ", ") + "]:\n" + kI + v + ".set_next_value(" + v + "_series, _v)");
        }
        bg();
        box();
    }
    else if (kind == "scale")
    {
        L(v + " = lv.scale(" + parent + ")");
        pos();
        size();
        range();
        L(v + ".set_total_tick_count(" + numOf(w.at("ticks"), 11) + ")");
        L(v + ".set_major_tick_every(" + numOf(w.at("majorEvery"), 5) + ")");
        L(v + ".set_label_show(True)");
        textColor();
        text();
        if (w.truthy("color"))
        {
            style("line_color", color(w.at("color")));
            style("line_color", color(w.at("color")), "lv.PART.ITEMS");
            style("line_color", color(w.at("color")), "lv.PART.INDICATOR");
        }
    }
    else if (kind == "table")
    {
        const Json& cells = w.at("cells").is_array() ? w.at("cells") : Json::array();
        double cols = 1;
        for (const Json& row : cells)
            cols = std::max(cols, row.is_array() ? static_cast<double>(row.size()) : NAN);
        L(v + " = lv.table(" + parent + ")");
        pos();
        size();
        L(v + ".set_row_count(" + std::to_string(cells.size()) + ")");
        L(v + ".set_column_count(" + str(cols) + ")");
        for (double c = 0; c < cols; ++c)
            L(v + ".set_column_width(" + str(c) + ", " + str(std::floor((w.w() - 2) / cols)) + ")");
        style("pad_all", "2", "lv.PART.ITEMS");
        for (std::size_t r = 0; r < cells.size(); ++r)
            if (cells[r].is_array())
                for (std::size_t c = 0; c < cells[r].size(); ++c)
                    L(v + ".set_cell_value(" + std::to_string(r) + ", " + std::to_string(c) + ", " + pyValue(cells[r][c]) + ")");
        textColor();
        text();
        bg();
        box();
    }
    else if (kind == "textarea")
    {
        L(v + " = lv.textarea(" + parent + ")");
        pos();
        size();
        L(v + ".set_text(" + textOf() + ")");
        style("pad_all", "2");
        textColor();
        text();
        bg();
        box();
    }
    else if (kind == "button")
    {
        L(v + " = lv.button(" + parent + ")");
        pos();
        size();
        style("pad_all", "0");
        L(v + "_label = lv.label(" + v + ")");
        L(v + "_label.set_text(" + textOf() + ")");
        L(v + "_label.center()");
        if (w.truthy("color"))
            L(v + "_label.set_style_text_color(" + color(w.at("color")) + ", 0)");
        text();
        bg();
        box();
        L(v + ".add_event_cb(lambda e: _emit(" + py(v) + "), lv.EVENT.CLICKED, None)");
        focus();
    }
    else if (kind == "list")
    {
        L(v + " = lv.list(" + parent + ")");
        pos();
        size();
        style("pad_all", "2");
        style("pad_row", "0");
        textColor();
        text();
        bg();
        box();
        L(v + "_buttons = _fill_list(" + v + ", " + py(v) + ", " + pyList(w.at("items")) + ", " + pyList(w.at("icons")) + ")");
    }
    else if (kind == "roller")
    {
        L(v + " = lv.roller(" + parent + ")");
        pos();
        size();
        L(v + ".set_options(" + itemsJoined() + ", 0)  # 0 = normal (not infinite)");
        L(v + ".set_selected(" + numOf(w.at("value"), 0) + ", False)");
        if (w.truthy("color"))
            style("bg_color", color(w.at("color")), "lv.PART.SELECTED");
        text();
        bg();
        box();
        onValue(v + ".get_selected(), selected_text(" + py(v) + ")");
        focus();
    }
    else if (kind == "dropdown")
    {
        L(v + " = lv.dropdown(" + parent + ")");
        pos();
        size();
        L(v + ".set_options(" + itemsJoined() + ")");
        L(v + ".set_selected(" + numOf(w.at("value"), 0) + ")");
        style("pad_ver", "2");
        textColor();
        text();
        bg();
        box();
        onValue(v + ".get_selected(), selected_text(" + py(v) + ")");
        focus();
    }
    else if (kind == "slider")
    {
        L(v + " = lv.slider(" + parent + ")");
        pos();
        size();
        range();
        if (w.at("barMode") == "symmetrical")
            L(v + ".set_mode(1)  # symmetrical");
        L(v + ".set_value(" + numOf(w.at("value"), 0) + ", False)");
        if (w.truthy("color"))
        {
            indicator();
            style("bg_color", color(w.at("color")), "lv.PART.KNOB");
        }
        bg();
        box();
        onValue(v + ".get_value()");
        focus();
    }
    else if (kind == "checkbox")
    {
        L(v + " = lv.checkbox(" + parent + ")");
        pos();
        size();
        L(v + ".set_text(" + textOf() + ")");
        if (w.truthy("checked"))
            L(v + ".add_state(lv.STATE.CHECKED)");
        textColor();
        text();
        bg();
        box();
        onValue(v + ".has_state(lv.STATE.CHECKED)");
        focus();
    }
    else if (kind == "switch")
    {
        L(v + " = lv.switch(" + parent + ")");
        pos();
        size();
        if (w.truthy("checked"))
            L(v + ".add_state(lv.STATE.CHECKED)");
        if (w.truthy("color"))
            style("bg_color", color(w.at("color")), "lv.PART.INDICATOR | lv.STATE.CHECKED");
        bg();
        box();
        onValue(v + ".has_state(lv.STATE.CHECKED)");
        focus();
    }
    else if (kind == "scrollbox")
    {
        L(v + " = lv.obj(" + parent + ")");
        pos();
        size();
        style("pad_all", "0");
        bg();
        box();
        textColor();
        text();
        focus();
    }
    else if (kind == "tabview")
    {
        const Json& items = w.at("items");
        const Json tabs = items.is_array() && !items.empty() ? items : Json::array({"Tab"});
        L(v + " = lv.tabview(" + parent + ")");
        pos();
        size();
        L(v + ".set_tab_bar_size(" + numOf(w.at("barSize"), 20) + ")");
        L(v + "_tabs = [" + v + ".add_tab(_t) for _t in " + pyList(tabs) + "]");
        L("for _t in " + v + "_tabs:\n" + kI + "_t.set_style_pad_all(0, 0)");
        L(v + ".set_active(" + numOf(w.at("value"), 0) + ", False)");
        textColor();
        text();
        bg();
        box();
        L("_bar = " + v + ".get_tab_bar()");
        L("for _i in range(_bar.get_child_count()):\n" + kI + "group.add_obj(_bar.get_child(_i))");
        onValue(v + ".get_tab_active(), selected_text(" + py(v) + ")");
    }
    if (turned)
    {
        std::string target, px, pyv;
        if (crop)
        {
            target = v + "_clip";
            px = num(w.w() / 2 - crop->x, 0);
            pyv = num(w.h() / 2 - crop->y, 0);
        }
        else if (stretch)
        {
            target = v;
            px = num(stretch->s / 2, 0);
            pyv = num(stretch->s / 2, 0);
        }
        else
        {
            target = v;
            px = "lv.pct(50)";
            pyv = "lv.pct(50)";
        }
        L(target + ".set_style_transform_pivot_x(" + px + ", 0)");
        L(target + ".set_style_transform_pivot_y(" + pyv + ", 0)");
        L(target + ".set_style_transform_rotation(" + str(angle * 10) + ", 0)  # " + str(angle) + "°");
    }
    if (w.has("opacity") && w.at("opacity").is_number() && w.number("opacity").value() < 100)
        style("opa", str(jsRound((std::max(0.0, *w.number("opacity")) * 255) / 100)));
    if (w.truthy("hidden"))
        L(v + ".add_flag(lv.obj.FLAG.HIDDEN)");
    return out;
}

} // namespace

std::string sceneToPython(const SceneDoc& doc, std::string_view moduleName)
{
    const std::string module(moduleName);
    std::vector<const SceneWidget*> widgets;
    // Kinds of a newer version have no Python here (the web app does not read them at all).
    for (const SceneWidget* w : creationOrder(doc))
        if (isKnownKind(w->kind()))
            widgets.push_back(w);
    std::vector<const SceneWidget*> lists, choosers;
    bool hasImage = false, hasQr = false, hasFill = false;
    for (const SceneWidget* w : widgets)
    {
        const std::string k = w->kind();
        if (k == "list")
            lists.push_back(w);
        if (k == "list" || k == "roller" || k == "dropdown" || k == "tabview")
            choosers.push_back(w);
        hasImage = hasImage || k == "image";
        hasQr = hasQr || k == "qrcode";
        hasFill = hasFill || (k == "line" && w->truthy("closed") && w->truthy("bg"));
    }
    const std::string example = !widgets.empty() && widgets[0]->kind() == "label" ? module + "." + widgets[0]->name() + ".set_text(\"Hi\")" : module + ".hide()";

    std::vector<std::string> parts;
    parts.push_back(join({"# Scene \"" + module + "\", generated by the scene editor.",
                          "# Do not edit this file by hand: changes are overwritten. Use it from code:", "#     import " + module,
                          "#     " + module + ".show()", "#     " + example, "import lvgl as lv"},
                         "\n"));

    std::vector<std::string> setup = {
        "root = lv.obj(lv.screen_active())",
        "root.set_pos(0, 0)",
        "root.set_size(160, 128)",
        "root.set_style_bg_color(" + color(Json(doc.bg), "0x000000") + ", 0)",
        "root.set_style_bg_opa(lv.OPA.COVER, 0)",
        "root.set_style_border_width(0, 0)",
        "root.set_style_radius(0, 0)",
        "root.set_style_pad_all(0, 0)",
        "root.remove_flag(lv.obj.FLAG.SCROLLABLE)",
        "root.add_flag(lv.obj.FLAG.HIDDEN)",
        "group = lv.group_create()",
        "_handlers = {}",
        "_last = {}",
    };
    if (hasQr)
        setup.push_back("_qr = {}");
    if (hasImage)
        setup.push_back("_DIR = __file__.rsplit(\"/\", 1)[0] if \"/\" in __file__ else \".\"");
    parts.push_back(join(setup, "\n"));

    parts.push_back(join({"def _emit(name, *args):", kI + "cb = _handlers.get(name)", kI + "if cb:", kI + kI + "cb(*args)"}, "\n"));

    if (hasFill)
        parts.push_back(join({"def _fill_tris(e, tris, color):",
                              kI + "\"\"\"Fill a closed line: draw its triangles (x1, y1, x2, y2, x3, y3, …) inside the object.\"\"\"",
                              kI + "a = lv.area_t()", kI + "e.get_target_obj().get_coords(a)", kI + "d = lv.draw_triangle_dsc_t()", kI + "d.init()",
                              kI + "d.color = color", kI + "d.opa = lv.OPA.COVER", kI + "layer = e.get_layer()", kI + "x, y = a.x1, a.y1", kI + "for i in range(0, len(tris), 6):",
                              // d.p[0] = … would change a copy: the binding hands out the C array as a new list.
                              kI + kI + "d.p = [{\"x\": x + tris[i], \"y\": y + tris[i + 1]}, {\"x\": x + tris[i + 2], \"y\": y + tris[i + 3]},",
                              kI + kI + "       {\"x\": x + tris[i + 4], \"y\": y + tris[i + 5]}]", kI + kI + "lv.draw_triangle(layer, d)"},
                             "\n"));

    if (hasQr)
    {
        std::vector<std::string> caps;
        for (int c : kQrCapacityM)
            caps.push_back(std::to_string(c));
        parts.push_back(join({"# Byte capacity of QR versions 1..40 (error correction M, as LVGL encodes).", "_QR_CAP = (" + join(caps, ", ") + ")", "", "",
                              "def set_qr(name, text):", kI + "\"\"\"Show `text` in QR code widget `name`.\"\"\"", kI + "qr, box = _qr[name]",
                              kI + "data = str(text).encode()", kI + "# Size the widget to exactly modules * scale: LVGL leaves the rest of",
                              kI + "# the box as a light row / column on the right and bottom.", kI + "v = 1",
                              kI + "while v < 40 and _QR_CAP[v - 1] < len(data):", kI + kI + "v += 1", kI + "scale = max(1, box // (17 + 4 * v))",
                              kI + "while v < 40 and (21 + 4 * v) * scale <= box:", kI + kI + "v += 1", kI + "qr.set_size((17 + 4 * v) * scale)",
                              kI + "qr.update(data, len(data))"},
                             "\n"));
    }
    else
        parts.push_back(join({"def set_qr(name, text):", kI + "\"\"\"Show `text` in a QR code widget (this scene has none).\"\"\"",
                              kI + "raise ValueError(\"no QR code named \" + name)"},
                             "\n"));

    if (!lists.empty())
        parts.push_back(join({"def _pick(name, index, text):", kI + "_last[name] = index", kI + "_emit(name, index, text)", "", "",
                              "def _fill_list(lst, name, items, icons=()):", kI + "lst.clean()", kI + "_items[name] = list(items)", kI + "buttons = []",
                              kI + "for i, text in enumerate(items):",
                              kI + kI + "icon = getattr(lv.SYMBOL, icons[i]) if i < len(icons) and icons[i] else None",
                              kI + kI + "b = lst.add_button(icon, text)", kI + kI + "b.set_style_pad_ver(4, 0)", kI + kI + "b.set_style_pad_hor(6, 0)",
                              kI + kI + "b.add_flag(lv.obj.FLAG.SCROLL_ON_FOCUS)",
                              kI + kI + "b.add_event_cb(lambda e, i=i, t=text: _pick(name, i, t), lv.EVENT.CLICKED, None)", kI + kI + "group.add_obj(b)",
                              kI + kI + "buttons.append(b)", kI + "return buttons"},
                             "\n"));

    std::vector<std::string> items;
    for (const SceneWidget* w : choosers)
    {
        const std::string k = w->kind();
        if (k != "list" && k != "tabview")
            continue;
        const Json& its = w->at("items");
        const bool emptyTabs = k == "tabview" && !(its.is_array() && !its.empty());
        items.push_back(py(w->name()) + ": " + (emptyTabs ? std::string("[\"Tab\"]") : pyList(its.is_null() ? Json::array() : its)));
    }
    parts.push_back("_items = {" + join(items, ", ") + "}");

    for (const SceneWidget* w : widgets)
        parts.push_back(join(widgetLines(doc, *w), "\n"));

    std::vector<std::string> chooserEntries;
    for (const SceneWidget* w : choosers)
        chooserEntries.push_back(py(w->name()) + ": (" + w->name() + ", " + py(w->kind()) + ")");
    parts.push_back("_choosers = {" + join(chooserEntries, ", ") + "}");

    std::vector<std::string> setItems = {"def set_items(name, items):", kI + "\"\"\"Replace the options of a menu list, roller or dropdown.\"\"\""};
    if (!lists.empty())
    {
        std::vector<std::string> globals;
        for (const SceneWidget* w : lists)
            globals.push_back(w->name() + "_buttons");
        setItems.push_back(kI + "global " + join(globals, ", "));
    }
    bool first = true;
    for (const SceneWidget* w : choosers)
    {
        const std::string k = w->kind();
        if (k == "tabview")
            continue;
        setItems.push_back(kI + (first ? "if" : "elif") + " name == " + py(w->name()) + ":");
        first = false;
        if (k == "list")
            setItems.push_back(kI + kI + w->name() + "_buttons = _fill_list(" + w->name() + ", " + py(w->name()) + ", items)");
        else if (k == "roller")
            setItems.push_back(kI + kI + w->name() + ".set_options(\"\\n\".join(items), 0)");
        else
            setItems.push_back(kI + kI + w->name() + ".set_options(\"\\n\".join(items))");
    }
    setItems.push_back(first ? kI + "raise ValueError(\"no menu list, roller or dropdown named \" + name)"
                             : kI + "else:\n" + kI + kI + "raise ValueError(\"no menu list, roller or dropdown named \" + name)");

    std::vector<std::string> tail = {
        "def on(name, cb):",
        kI + "\"\"\"Call cb when widget `name` is used with the hub buttons.",
        "",
        kI + "button: cb()   menu list / roller / dropdown / tabs: cb(index, text)",
        kI + "slider: cb(value)   checkbox / switch: cb(checked)",
        kI + "Callbacks run inside lv.timer_handler(), so keep calling it.",
        kI + "\"\"\"",
        kI + "_handlers[name] = cb",
        "",
        "",
        "def show():",
        kI + "\"\"\"Show this scene (hiding everything else on the screen) and give it the button focus.\"\"\"",
        kI + "scr = lv.screen_active()",
        kI + "for i in range(scr.get_child_count()):",
        kI + kI + "scr.get_child(i).add_flag(lv.obj.FLAG.HIDDEN)",
        kI + "root.remove_flag(lv.obj.FLAG.HIDDEN)",
        kI + "group.set_default()",
        kI + "if group.get_focused() is None:",
        kI + kI + "group.focus_next()  # widgets added while root was hidden have no focus yet",
        "",
        "",
        "def hide():",
        kI + "\"\"\"Hide this scene.\"\"\"",
        kI + "root.add_flag(lv.obj.FLAG.HIDDEN)",
        "",
        "",
        "def is_shown():",
        kI + "\"\"\"True while this scene is visible.\"\"\"",
        kI + "return not root.has_flag(lv.obj.FLAG.HIDDEN)",
        "",
        "",
    };
    tail.insert(tail.end(), setItems.begin(), setItems.end());
    for (const std::string& line : std::vector<std::string>{
             "",
             "",
             "def selected_index(name):",
             kI + "\"\"\"Selected item of a menu list (last picked), roller, dropdown or tabs; -1 = none.\"\"\"",
             kI + "w, kind = _choosers[name]",
             kI + "if kind == \"list\":",
             kI + kI + "return _last.get(name, -1)",
             kI + "if kind == \"tabview\":",
             kI + kI + "return w.get_tab_active()",
             kI + "return w.get_selected()",
             "",
             "",
             "def selected_text(name):",
             kI + "\"\"\"Text of the selected item (see selected_index); \"\" = none.\"\"\"",
             kI + "w, kind = _choosers[name]",
             kI + "items = _items[name] if kind in (\"list\", \"tabview\") else w.get_options().split(\"\\n\")",
             kI + "i = selected_index(name)",
             kI + "return items[i] if 0 <= i < len(items) else \"\"",
         })
        tail.push_back(line);
    parts.push_back(join(tail, "\n"));
    return join(parts, "\n\n\n") + "\n";
}

} // namespace b2op::scene
