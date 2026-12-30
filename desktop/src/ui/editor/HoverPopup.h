#pragma once

#include "docs/DocView.h"

#include <imgui_internal.h>

#include <chrono>
#include <string>

namespace b2op::ui
{

/// Where something of `size` goes beside `anchor` so that all of it is on the screen: above it
/// (or `below` it), else on the other side; without room on either on the larger one, no higher
/// than that.
ImRect placeBeside(const ImRect& anchor, ImVec2 size, bool below = false);

/// Help from the language server beside a name. The mouse can go onto it: its text can be
/// selected and copied, long help scrolls. It stays while it is used.
class HoverPopup
{
  public:
    /// Shows help beside a name, or other help in the place of what is shown.
    void show(const std::string& markdown, const ImRect& name);
    void close() { m_isOpen = false; }
    bool isOpen() const { return m_isOpen; }
    /// Draws it, once per frame. `onName`: the mouse is on the name it is about. Links are the
    /// caller's to follow.
    DocView::Events draw(bool onName);

    // ── For tests ────────────────────────────────────────────────────────────────────────

    const DocView& view() const { return m_view; }
    const ImRect& area() const { return m_area; }

  private:
    DocView m_view;
    std::string m_markdown;
    ImRect m_name;
    ImRect m_area;
    bool m_isOpen = false;
    int m_frame = 0;
    /// When it was last in use: the way from the name to it may lead over something else.
    std::chrono::steady_clock::time_point m_used;
};

} // namespace b2op::ui
