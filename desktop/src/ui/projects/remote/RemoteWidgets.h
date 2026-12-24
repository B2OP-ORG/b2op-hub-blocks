#pragma once

#include "base/Json.h"
#include "remote/Edit.h"
#include "remote/Layout.h"

#include <imgui.h>

#include <map>
#include <optional>
#include <string>

namespace b2op::ui
{

/// How a remote widget card is drawn (the web app's RemoteWidgetCard.tsx and widgets.tsx).
struct RemoteWidgetLook
{
    /// Run or preview: the finished look (the name only), else the editor's (name and id).
    bool showing = false;
    bool selected = false;
    /// Its name or id clashes with another widget of the project.
    bool conflict = false;
    /// Being moved: lifted with a shadow.
    bool dragging = false;
    /// Control values by name, while the controller is live; none: every control at rest.
    const std::map<std::string, base::Json>* values = nullptr;
    /// What an indicator shows; none: nothing yet ("—").
    std::optional<base::Json> indicator;
    /// Takes the keys: a ring around its control.
    bool focused = false;
    /// What is typed into a text input (shown instead of the hint).
    std::string draft;
};

/// Where a widget's parts are, in its upright frame (remote::uprightFrame(): contents turned back
/// by the nearest quarter turn, (0, 0) the top-left corner of that box).
struct RemoteParts
{
    remote::Upright frame;
    remote::Box body;
    /// What takes the pointer: slider track, switch, button, joystick pad, text field.
    remote::Box control;
    /// A text input's Send button.
    remote::Box send;
    /// A slider or switch runs bottom to top.
    bool vertical = false;
};
RemoteParts remoteParts(const remote::Widget& w, const RemoteWidgetLook& look, float factor);
/// A point of the layout in the widget's upright frame, and back.
remote::Vec toUpright(const remote::Widget& w, remote::Vec p);
remote::Vec fromUpright(const remote::Widget& w, remote::Vec p);

/// Draws a widget's card. `centre`: the middle of its box on the screen; `factor`: pixels per
/// layout unit. Turned widgets keep their contents upright to the nearest quarter turn.
void drawRemoteWidget(ImDrawList& draw, const remote::Widget& w, ImVec2 centre, float factor, const RemoteWidgetLook& look);

/// The LED colour of a widget ("#rgb" / "#rrggbb", else the default green).
ImU32 remoteLedColour(const remote::Widget& w);

/// The palette icon of a widget kind.
const char* remoteKindIcon(std::string_view kind);
/// The kind's name ("Slider").
std::string remoteKindLabel(std::string_view kind);

} // namespace b2op::ui
