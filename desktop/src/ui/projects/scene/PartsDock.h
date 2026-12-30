#pragma once

#include "SceneEditorState.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <functional>
#include <string>

namespace b2op::ui
{

/// The dock space of a visual editor's tab, where its parts (palette, properties, …) are
/// docked around the editor's own area. The arrangement is the one of all tabs of that editor
/// (SceneEditorState): built from it, and a change made by dragging goes back into it.
class PartsDock
{
  public:
    /// The window name of a part.
    using Name = std::function<std::string(const std::string& part)>;

    /// The dock space, `size` big at the cursor. Returns its class, for the parts' windows
    /// (ImGui::SetNextWindowClass()), and leaves the central node in central().
    const ImGuiWindowClass& draw(SceneEditorState& state, const std::string& id, ImVec2 size, const Name& name);
    /// Where nothing is docked: the editor's own area. Null before draw().
    const ImGuiDockNode* central() const;
    /// After the parts' windows: takes over a changed arrangement (not while the mouse is down).
    void read(SceneEditorState& state, const Name& name);

  private:
    void build(SceneEditorState& state, ImVec2 size, const Name& name);

    unsigned m_dockspace = 0;
    unsigned m_built = 0;
    std::string m_signature;
    ImGuiWindowClass m_class;
};

} // namespace b2op::ui
