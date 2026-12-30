#pragma once

#include "base/Json.h"
#include "remote/Layout.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Keyboard and gamepad for the remote controller: desktop only, and kept in the app's data, not in
// the .remote file, so the format stays the web app's. A widget's assignment names an input per
// slot, as ImGui names them ("W", "Space", "GamepadFaceDown"; axes "GamepadLStickX", triggers
// "GamepadL2"):
//
//   button, switch  "key", "pad"
//   slider          "less", "more" (keys), "padLess", "padMore" (gamepad buttons), "axis"
//   joystick        "keys" = "x" (left, right), "y" (down, up) or "xy" (all four);
//                   "left", "right", "down", "up" (keys); "stick" = "left" or "right"
namespace b2op::remote
{

/// Slot → input name, for one widget.
using Assignment = std::map<std::string, std::string>;
/// By widget uid.
using Assignments = std::map<std::string, Assignment>;

/// Gamepad axes a slider takes: the sticks' two directions and the triggers.
const std::vector<std::string>& gamepadAxes();
/// Gamepad buttons for buttons, switches and slider steps.
const std::vector<std::string>& gamepadButtons();
/// The slots that hold keyboard keys, in the order the properties show them.
std::vector<std::string> keySlots(const Widget& w, const Assignment& assignment);
/// Every key assigned in a layout: key name → uids of the widgets using it, in layout order.
std::map<std::string, std::vector<std::string>> assignedKeys(const Layout& layout, const Assignments& assignments);

/// Assignments of every layout, by SceneEditorState::key() of the layout's folder and path, in a
/// JSON file of the app's data. Saved on each change.
class InputStore
{
  public:
    explicit InputStore(std::filesystem::path file);

    const Assignments& of(const std::string& layoutKey) const;
    /// An empty assignment removes the widget's.
    void set(const std::string& layoutKey, const std::string& uid, Assignment assignment);

  private:
    void save() const;

    std::filesystem::path m_file;
    std::map<std::string, Assignments> m_layouts;
};

/// How far an input is pressed now: 0 up, 1 fully down; between for triggers and stick directions.
using InputLevel = std::function<float(std::string_view name)>;

/// Turns the assigned inputs into control values, frame by frame. Buttons follow their inputs,
/// switches toggle on a press, slider keys step (repeating while held), a slider's axis moves it
/// from its start value towards min or max, joysticks follow their keys or stick. Only changes are
/// given, so the pointer and the inputs share the controls.
class InputMapper
{
  public:
    struct Change
    {
        std::string name;
        Json value;
        /// One of many (slider and joystick moves), sent with the next merged update.
        bool merge = false;
    };
    /// Before the first repeat of a held slider key, and between repeats (seconds).
    static constexpr double kRepeatDelay = 0.3;
    static constexpr double kRepeatRate = 0.05;

    /// One frame at `now` (seconds). `active`: the inputs count (the controller has the focus and
    /// no text field takes the keys); otherwise everything counts as let go. `values`: what the
    /// controls are at now (none: at rest).
    std::vector<Change> update(const Layout& layout, const Assignments& assignments, const InputLevel& level, bool active, double now,
                               const std::map<std::string, Json>* values);
    /// Forgets what it held, without changes (the mode changed, the controls are at rest).
    void reset() { m_held.clear(); }
    /// A slider key is held: frames are needed for its repeats.
    bool repeating() const;
    /// Something it moved is not at rest.
    bool holding() const;

  private:
    struct Held
    {
        bool down = false;
        int direction = 0;
        double next = 0;
        std::optional<double> axis;
        std::optional<std::pair<int, int>> stick;
    };
    std::map<std::string, Held> m_held;
};

} // namespace b2op::remote
