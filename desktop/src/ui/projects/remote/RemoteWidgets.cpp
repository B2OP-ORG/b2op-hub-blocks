// Remote controller widgets as the web app draws them (src/ui/remote/widgets.tsx and
// RemoteWidgetCard.tsx): sizes in layout units (CSS pixels at 100 %), the app's palette.

#include "RemoteWidgets.h"

#include "base/JsValue.h"
#include "i18n/Translations.h"
#include "remote/Edit.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <numbers>

namespace b2op::ui
{

using base::Json;
using i18n::tr;
using remote::Widget;

namespace
{

constexpr double kRadius = 8;
/// Between a track's edge and its knob.
constexpr double kInset = 3;
constexpr ImU32 kWhite = IM_COL32_WHITE;

/// Text is drawn at whole pixel sizes: every size is a font of its own in the atlas, and zooming
/// through fractional sizes would grow it without end (as the block canvas does).
float textPixels(double size, float f)
{
    return std::round(static_cast<float>(size) * f);
}

/// Smaller text is left out.
constexpr float kMinTextPixels = 4;

/// Width of a text in layout units, at `f` pixels per unit.
double textWidth(ImFont* font, double size, std::string_view text, float f)
{
    const float pixels = textPixels(size, f);
    if (f <= 0 || text.empty() || pixels < kMinTextPixels)
        return 0;
    return font->CalcTextSizeA(pixels, FLT_MAX, 0, text.data(), text.data() + text.size()).x / f;
}

/// Draws in a card's own frame: (0, 0) its top-left corner, layout units.
struct Pen
{
    ImDrawList& d;
    ImVec2 origin;
    float f;

    ImVec2 at(double x, double y) const { return {origin.x + static_cast<float>(x) * f, origin.y + static_cast<float>(y) * f}; }
    float s(double v) const { return static_cast<float>(v) * f; }

    /// Width of a text in layout units.
    double width(ImFont* font, double size, std::string_view text) const { return textWidth(font, size, text, f); }
    /// The text, cut with "…" to fit `maxWidth` (0: any width).
    std::string fit(ImFont* font, double size, std::string_view text, double maxWidth) const
    {
        if (maxWidth <= 0 || width(font, size, text) <= maxWidth)
            return std::string(text);
        std::string cut(text);
        while (!cut.empty())
        {
            // Whole UTF-8 characters.
            do
                cut.pop_back();
            while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80);
            if (width(font, size, cut + "…") <= maxWidth)
                return cut + "…";
        }
        return "";
    }
    /// A text with its top-left corner at (x, y).
    void text(ImFont* font, double size, double x, double y, ImU32 colour, std::string_view t) const
    {
        const float pixels = textPixels(size, f);
        if (pixels < kMinTextPixels || t.empty())
            return;
        const ImVec2 p = at(x, y);
        d.AddText(font, pixels, {std::round(p.x), std::round(p.y)}, colour, t.data(), t.data() + t.size());
    }
    void rect(double x, double y, double w, double h, ImU32 colour, double rounding, ImDrawFlags flags = 0) const
    {
        if (w <= 0 || h <= 0)
            return;
        d.AddRectFilled(at(x, y), at(x + w, y + h), colour, s(rounding), flags);
    }
    void frame(double x, double y, double w, double h, ImU32 colour, double rounding, double thickness) const
    {
        if (w <= 0 || h <= 0)
            return;
        const float t = std::max(1.0f, s(thickness));
        const float half = t / 2;
        const ImVec2 a = at(x, y);
        const ImVec2 b = at(x + w, y + h);
        d.AddRect({a.x + half, a.y + half}, {b.x - half, b.y - half}, colour, std::max(0.0f, s(rounding) - half), t);
    }
    void circle(double x, double y, double r, ImU32 colour) const
    {
        if (r > 0)
            d.AddCircleFilled(at(x, y), s(r), colour);
    }
    void ring(double x, double y, double r, ImU32 colour, double thickness) const
    {
        if (r > 0)
            d.AddCircle(at(x, y), s(r), colour, 0, std::max(1.0f, s(thickness)));
    }
};

/// Text sizes in layout units (CSS px) and the height of a line of them.
double lineOf(double size)
{
    return size * 1.3;
}

ImFont* regular()
{
    return fonts().regular;
}

ImFont* bold()
{
    return fonts().bold;
}

std::optional<Json> valueOf(const RemoteWidgetLook& look, const std::string& name)
{
    if (!look.values)
        return std::nullopt;
    const auto it = look.values->find(name);
    if (it == look.values->end())
        return std::nullopt;
    return it->second;
}

/// A white knob with a little shadow.
void knob(const Pen& p, double cx, double cy, double r)
{
    p.circle(cx, cy + 1, r, IM_COL32(0, 0, 0, 0x50));
    p.circle(cx, cy, r, kWhite);
}

/// The value a slider shows.
double sliderValue(const Widget& w, const RemoteWidgetLook& look)
{
    const double initial = w.numberOr("initial", 0);
    return look.values ? remote::numberOf(valueOf(look, w.name()).value_or(Json()), initial) : initial;
}

/// A slider's track in its body: the value takes the rest (beside it, or below when vertical).
remote::Box sliderTrack(const Widget& w, const remote::Box& body, const RemoteWidgetLook& look, float f)
{
    const std::string label = remote::formatValue(Json(sliderValue(w, look)), w.text("valueType") == "float");
    if (remote::isVertical(w.w(), w.h()))
        return {body.x, body.y, body.w, std::max(0.0, body.h - 4 - lineOf(16))};
    return {body.x, body.y, std::max(0.0, body.w - 12 - std::max(44.0, textWidth(bold(), 16, label, f))), body.h};
}

/// Slider: a pill track with the knob inside, horizontal or bottom to top; the value beside it.
void slider(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const double min = w.numberOr("min", -100);
    const double max = w.numberOr("max", 100);
    const bool isFloat = w.text("valueType") == "float";
    const bool vertical = remote::isVertical(w.w(), w.h());
    const double v = sliderValue(w, look);
    const double frac = max > min ? std::clamp((v - min) / (max - min), 0.0, 1.0) : 0;
    const std::string label = remote::formatValue(Json(v), isFloat);
    const double size = 16;
    const double labelW = p.width(bold(), size, label);
    const remote::Box track = sliderTrack(w, {bx, by, bw, bh}, look, p.f);
    const double tx = track.x;
    const double ty = track.y;
    const double tw = track.w;
    const double th = track.h;
    if (vertical)
        p.text(bold(), size, bx + (bw - labelW) / 2, by + th + 4, palette().text, label);
    else
        p.text(bold(), size, bx + bw - labelW, by + (bh - lineOf(size)) / 2 + size * 0.1, palette().text, label);
    if (tw <= 0 || th <= 0)
        return;
    const double thick = std::min(tw, th);
    const double knobD = std::max(0.0, thick - kInset * 2);
    const double length = vertical ? th : tw;
    const double travel = std::max(0.0, length - kInset * 2 - knobD);
    const double offset = kInset + frac * travel;
    const double filled = frac * travel + knobD + kInset * 2;
    p.rect(tx, ty, tw, th, palette().border, thick / 2);
    if (vertical)
        p.rect(tx, ty + th - filled, tw, filled, palette().accent, thick / 2);
    else
        p.rect(tx, ty, filled, th, palette().accent, thick / 2);
    if (vertical)
        knob(p, tx + tw / 2, ty + th - offset - knobD / 2, knobD / 2);
    else
        knob(p, tx + offset + knobD / 2, ty + th / 2, knobD / 2);
}

/// Switch: a pill with the knob inside (right or up when on), ON / OFF on the free side.
void toggleSwitch(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const bool on = look.values && valueOf(look, w.name()) == Json(true);
    const bool vertical = remote::isVertical(w.w(), w.h());
    if (bw <= 0 || bh <= 0)
        return;
    const double thick = std::min(bw, bh);
    const double knobD = std::max(0.0, thick - kInset * 2);
    p.rect(bx, by, bw, bh, on ? palette().accent : palette().border, thick / 2);
    const std::string label = on ? "ON" : "OFF";
    const double size = std::clamp(vertical ? bw * 0.30 : bh * 0.38, 10.0, 18.0);
    const double lw = p.width(bold(), size, label);
    const double lh = size * 1.2;
    const ImU32 colour = on ? palette().accentText : palette().dimText;
    if (vertical)
    {
        const double cy = on ? (bh + kInset + knobD) / 2 : (bh - kInset - knobD) / 2;
        p.text(bold(), size, bx + (bw - lw) / 2, by + cy - lh / 2, colour, label);
        knob(p, bx + bw / 2, by + (on ? kInset : bh - kInset - knobD) + knobD / 2, knobD / 2);
    }
    else
    {
        const double edge = knobD / 2 + kInset;
        p.text(bold(), size, on ? bx + edge : bx + bw - edge - lw, by + (bh - lh) / 2, colour, label);
        knob(p, bx + (on ? bw - kInset - knobD : kInset) + knobD / 2, by + bh / 2, knobD / 2);
    }
}

void pushButton(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const bool down = look.values && valueOf(look, w.name()) == Json(true);
    if (down)
        p.rect(bx, by, bw, bh, palette().accent, 8);
    p.frame(bx, by, bw, bh, palette().accent, 8, 1);
    const double size = 15;
    const std::string label = p.fit(bold(), size, w.name(), bw - 12);
    const double lw = p.width(bold(), size, label);
    p.text(bold(), size, bx + (bw - lw) / 2, by + (bh - size * 1.2) / 2, down ? palette().accentText : palette().text, label);
}

/// The joystick's round pad: a square box in its body.
remote::Box joystickPad(const remote::Box& body)
{
    const double d = std::max(0.0, std::min(body.w, body.h - lineOf(11) - 4));
    return {body.x + (body.w - d) / 2, body.y, d, d};
}

/// A text input's field and its Send button.
std::pair<remote::Box, remote::Box> textInputParts(const remote::Box& body, float f)
{
    const double buttonW = textWidth(bold(), 14, tr("console.send"), f) + 28;
    const double fieldW = std::max(0.0, body.w - buttonW - 6);
    return {{body.x, body.y, fieldW, body.h}, {body.x + body.w - buttonW, body.y, buttonW, body.h}};
}

void joystick(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const auto [nx, ny] = remote::joystickNames(w.name());
    const double range = w.numberOr("max", 100);
    const double x = look.values ? remote::numberOf(valueOf(look, nx).value_or(Json())) : 0;
    const double y = look.values ? remote::numberOf(valueOf(look, ny).value_or(Json())) : 0;
    const double size = 11;
    const double d = joystickPad({bx, by, bw, bh}).w;
    const double cx = bx + bw / 2;
    const double cy = by + d / 2;
    p.circle(cx, cy, d / 2, palette().inputBg);
    p.ring(cx, cy, d / 2 - 0.5, palette().border, 1);
    const double kx = range != 0 ? x / range * 0.33 * d : 0;
    const double ky = range != 0 ? y / range * 0.33 * d : 0;
    p.circle(cx + kx, cy - ky + 2, d * 0.17, IM_COL32(0, 0, 0, 0x40));
    p.circle(cx + kx, cy - ky, d * 0.17, palette().accent);
    const std::string label = "x " + base::jsNumberToString(x) + " · y " + base::jsNumberToString(y);
    const double lw = p.width(regular(), size, label);
    p.text(regular(), size, bx + (bw - lw) / 2, by + d + 4, palette().dimText, label);
}

void textInput(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const std::string send = tr("console.send");
    const auto [field, sendBox] = textInputParts({bx, by, bw, bh}, p.f);
    const double buttonW = sendBox.w;
    const double fieldW = field.w;
    p.rect(bx, by, fieldW, bh, palette().inputBg, 8);
    p.frame(bx, by, fieldW, bh, palette().border, 8, 1);
    if (look.values)
    {
        const std::optional<Json> sent = valueOf(look, w.name());
        const std::string text = !look.draft.empty() ? look.draft
                                 : sent && sent->is_string() && !sent->get<std::string>().empty() ? tr("remote.sent", {{"value", sent->get<std::string>()}})
                                                                                                    : tr("remote.typeEnter");
        p.text(regular(), 15, bx + 10, by + (bh - 15 * 1.2) / 2, look.draft.empty() ? palette().dimText : palette().text,
               p.fit(regular(), 15, text, fieldW - 20));
    }
    p.rect(bx + bw - buttonW, by, buttonW, bh, palette().accent, 8);
    p.text(bold(), 14, bx + bw - buttonW + 14, by + (bh - 14 * 1.2) / 2, palette().accentText, send);
}

void display(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const double size = 22;
    const std::string text = p.fit(bold(), size, remote::formatValue(look.indicator, w.text("valueType") == "float"), bw);
    p.text(bold(), size, bx, by + (bh - size * 1.25) / 2, palette().text, text);
}

void led(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const std::optional<Json>& v = look.indicator;
    const bool on = v && (*v == Json(true) || (v->is_number() && v->get<double>() != 0));
    const ImU32 colour = remoteLedColour(w);
    const double cx = bx + bw / 2;
    const double cy = by + bh / 2;
    if (on)
        for (int i = 6; i >= 1; --i)
            p.circle(cx, cy, 14 + i * 2, withAlpha(colour, 0.06f * static_cast<float>(7 - i)));
    p.circle(cx, cy, 14, on ? colour : palette().inputBg);
    p.ring(cx, cy, 13.5, palette().border, 1);
}

void gauge(const Pen& p, const Widget& w, double bx, double by, double bw, double bh, const RemoteWidgetLook& look)
{
    const double min = w.numberOr("min", 0);
    const double max = w.numberOr("max", 100);
    const double v = remote::numberOf(look.indicator.value_or(Json()), min);
    const double frac = max > min ? std::clamp((v - min) / (max - min), 0.0, 1.0) : 0;
    const std::string label = remote::formatValue(look.indicator, w.text("valueType") != "int");
    if (w.text("style") == "dial")
    {
        const double labelH = lineOf(13);
        const double room = std::max(0.0, bh - labelH);
        const double s = std::min(bw / 100, room / 56);
        const double ox = bx + (bw - 100 * s) / 2;
        const double oy = by + (room - 56 * s) / 2;
        const ImVec2 c = p.at(ox + 50 * s, oy + 50 * s);
        const float r = p.s(42 * s);
        const float thick = p.s(8 * s);
        const auto arc = [&](double to, ImU32 colour) {
            if (r <= 0 || thick <= 0)
                return;
            const float a0 = std::numbers::pi_v<float>;
            const float a1 = a0 + static_cast<float>(to) * std::numbers::pi_v<float>;
            p.d.PathArcTo(c, r, a0, a1, 32);
            p.d.PathStroke(colour, thick);
            p.d.AddCircleFilled({c.x - r, c.y}, thick / 2, colour);
            p.d.AddCircleFilled({c.x + r * std::cos(a1), c.y + r * std::sin(a1)}, thick / 2, colour);
        };
        arc(1, palette().border);
        if (frac > 0)
            arc(frac, palette().accent);
        const double a = std::numbers::pi * (1 - frac);
        p.d.AddLine(c, p.at(ox + (50 + 38 * std::cos(a)) * s, oy + (50 - 38 * std::sin(a)) * s), palette().text, std::max(1.0f, p.s(2.5 * s)));
        p.d.AddCircleFilled(c, p.s(3.5 * s), palette().text);
        const double lw = p.width(regular(), 13, label);
        p.text(regular(), 13, bx + (bw - lw) / 2, by + room, palette().text, label);
        return;
    }
    const double rowH = lineOf(13);
    const double total = 14 + 6 + rowH;
    const double y0 = by + (bh - total) / 2;
    p.rect(bx, y0, bw, 14, palette().inputBg, 7);
    if (frac > 0)
        p.rect(bx, y0, bw * frac, 14, palette().accent, 7, frac < 1 ? ImDrawFlags_RoundCornersLeft : 0);
    p.frame(bx, y0, bw, 14, palette().border, 7, 1);
    const double ry = y0 + 20;
    const std::string lo = base::jsNumberToString(min);
    const std::string hi = base::jsNumberToString(max);
    p.text(regular(), 11, bx, ry + 2, palette().dimText, lo);
    p.text(regular(), 11, bx + bw - p.width(regular(), 11, hi), ry + 2, palette().dimText, hi);
    const double lw = p.width(regular(), 13, label);
    p.text(regular(), 13, bx + (bw - lw) / 2, ry, palette().text, label);
}

/// A card's body, below its name line, in its upright frame.
remote::Box bodyOf(const Widget& w, const remote::Upright& f, bool showing)
{
    const double padX = showing ? 12 : 10;
    double top = 6;
    if (!showing)
        top += lineOf(11) + 2;
    else if (w.kind() != "button")
        top += 14 * 1.25 + 2;
    return {padX, top, std::max(0.0, f.w - padX * 2), std::max(0.0, f.h - 8 - top)};
}

/// The part of a widget that takes the pointer, in its upright frame.
remote::Box controlOf(const Widget& shown, const remote::Box& body, const RemoteWidgetLook& look, float f)
{
    const std::string kind = shown.kind();
    if (kind == "slider")
        return sliderTrack(shown, body, look, f);
    if (kind == "joystick")
        return joystickPad(body);
    if (kind == "text_input")
        return textInputParts(body, f).first;
    return body;
}

} // namespace

RemoteParts remoteParts(const Widget& w, const RemoteWidgetLook& look, float factor)
{
    RemoteParts parts;
    parts.frame = remote::uprightFrame(w);
    Widget shown = w;
    if (parts.frame.quarter != 0)
        shown.json.update({{"w", parts.frame.w}, {"h", parts.frame.h}});
    parts.body = bodyOf(w, parts.frame, look.showing);
    parts.control = controlOf(shown, parts.body, look, factor);
    if (w.kind() == "text_input")
        parts.send = textInputParts(parts.body, factor).second;
    parts.vertical = remote::isVertical(parts.frame.w, parts.frame.h);
    return parts;
}

remote::Vec toUpright(const Widget& w, remote::Vec p)
{
    const remote::Upright f = remote::uprightFrame(w);
    const remote::Vec r = remote::rotateVec(p.x - (w.x() + w.w() / 2), p.y - (w.y() + w.h() / 2), -f.tilt);
    return {r.x + f.w / 2, r.y + f.h / 2};
}

remote::Vec fromUpright(const Widget& w, remote::Vec p)
{
    const remote::Upright f = remote::uprightFrame(w);
    const remote::Vec r = remote::rotateVec(p.x - f.w / 2, p.y - f.h / 2, f.tilt);
    return {w.x() + w.w() / 2 + r.x, w.y() + w.h() / 2 + r.y};
}

ImU32 remoteLedColour(const Widget& w)
{
    std::string hex = w.text("color");
    if (hex.empty())
        hex = "#22c55e";
    const auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    };
    if (hex.size() == 4 && hex[0] == '#')
        hex = std::string("#") + hex[1] + hex[1] + hex[2] + hex[2] + hex[3] + hex[3];
    if (hex.size() == 7 && hex[0] == '#' && std::all_of(hex.begin() + 1, hex.end(), [&](char c) { return digit(c) >= 0; }))
    {
        const auto byte = [&](int i) { return static_cast<unsigned>(digit(hex[static_cast<std::size_t>(i)]) * 16 + digit(hex[static_cast<std::size_t>(i) + 1])); };
        return IM_COL32(byte(1), byte(3), byte(5), 0xFF);
    }
    return IM_COL32(0x22, 0xC5, 0x5E, 0xFF);
}

const char* remoteKindIcon(std::string_view kind)
{
    if (kind == "slider")
        return icons::kSlidersHorizontal;
    if (kind == "switch")
        return icons::kToggleRight;
    if (kind == "button")
        return icons::kMousePointerClick;
    if (kind == "joystick")
        return icons::kJoystick;
    if (kind == "text_input")
        return icons::kTextCursorInput;
    if (kind == "display")
        return icons::kHash;
    if (kind == "led")
        return icons::kLightbulb;
    if (kind == "gauge")
        return icons::kGauge;
    return icons::kBox;
}

std::string remoteKindLabel(std::string_view kind)
{
    return remote::isKnownKind(kind) ? tr("remote.kinds." + std::string(kind)) : std::string(kind);
}

void drawRemoteWidget(ImDrawList& draw, const Widget& w, ImVec2 centre, float factor, const RemoteWidgetLook& look)
{
    // The contents turn back by the nearest quarter turn and lay out for the box as it then
    // stands; the card is that upright box, turned by what is left.
    const remote::Upright f = remote::uprightFrame(w);
    Widget shown = w;
    if (f.quarter != 0)
        shown.json.update({{"w", f.w}, {"h", f.h}});
    const int first = draw.VtxBuffer.Size;
    const Pen p{draw, {centre.x - static_cast<float>(f.w) * factor / 2, centre.y - static_cast<float>(f.h) * factor / 2}, factor};

    if (look.dragging)
        p.rect(0, 4, f.w, f.h, palette().shadow, kRadius);
    p.rect(0, 0, f.w, f.h, palette().surface, kRadius);
    const bool strong = look.selected || look.conflict;
    p.frame(0, 0, f.w, f.h, look.conflict ? palette().danger : look.selected ? palette().accent : palette().border, kRadius, strong ? 2 : 1);

    const std::string kind = w.kind();
    const double padX = look.showing ? 12 : 10;
    const double room = f.w - padX * 2;
    if (look.showing)
    {
        // The finished look: just the name (a button carries its name itself).
        if (kind != "button")
            p.text(bold(), 14, padX, 6, palette().text, p.fit(bold(), 14, w.name(), room));
    }
    else
    {
        const std::string head = kind == "button" ? remoteKindLabel(kind) : w.name();
        const std::string id = kind == "joystick" ? "#" + std::to_string(w.id()) + "/" + base::jsNumberToString(w.numberOr("idY", w.id() + 1))
                                                  : "#" + std::to_string(w.id());
        const std::string tail = " · " + id;
        const double tailW = p.width(regular(), 11, tail);
        const std::string name = p.fit(regular(), 11, head, std::max(0.0, room - tailW));
        p.text(regular(), 11, padX, 6, palette().dimText, name);
        const double nameW = p.width(regular(), 11, name);
        p.text(regular(), 11, padX + nameW, 6, withAlpha(palette().dimText, 0.7f), p.fit(regular(), 11, tail, std::max(0.0, room - nameW)));
    }
    const remote::Box body = bodyOf(w, f, look.showing);
    const double bx = body.x;
    const double by = body.y;
    const double bw = body.w;
    const double bh = body.h;
    if (kind == "slider")
        slider(p, shown, bx, by, bw, bh, look);
    else if (kind == "switch")
        toggleSwitch(p, shown, bx, by, bw, bh, look);
    else if (kind == "button")
        pushButton(p, shown, bx, by, bw, bh, look);
    else if (kind == "joystick")
        joystick(p, shown, bx, by, bw, bh, look);
    else if (kind == "text_input")
        textInput(p, shown, bx, by, bw, bh, look);
    else if (kind == "display")
        display(p, shown, bx, by, bw, bh, look);
    else if (kind == "led")
        led(p, shown, bx, by, bw, bh, look);
    else if (kind == "gauge")
        gauge(p, shown, bx, by, bw, bh, look);

    if (look.focused)
    {
        const remote::Box c = controlOf(shown, body, look, factor);
        const double r = kind == "joystick" ? c.w / 2 + 3 : kind == "slider" || kind == "switch" ? std::min(c.w, c.h) / 2 + 3 : 10;
        p.frame(c.x - 3, c.y - 3, c.w + 6, c.h + 6, withAlpha(palette().accent, 0.8f), r, 2);
    }

    // What is left of the turn, about the centre.
    if (f.tilt != 0)
    {
        const float r = static_cast<float>(f.tilt * std::numbers::pi / 180);
        const float c = std::cos(r);
        const float s = std::sin(r);
        for (int i = first; i < draw.VtxBuffer.Size; ++i)
        {
            ImVec2& pos = draw.VtxBuffer[i].pos;
            const float x = pos.x - centre.x;
            const float y = pos.y - centre.y;
            pos = {centre.x + x * c - y * s, centre.y + x * s + y * c};
        }
    }
}

} // namespace b2op::ui
