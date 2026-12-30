#pragma once

#include "ui/CanvasView.h"
#include "ui/Dialogs.h"
#include "ui/Notices.h"
#include "ui/Widgets.h"

#include <memory>
#include <optional>
#include <string>

namespace b2op::ui
{

/// Developers' window with every widget in every state (--widget-gallery). Its texts are
/// English on purpose: nobody else sees them.
class WidgetGallery
{
  public:
    WidgetGallery(Dialogs& dialogs, Notices& notices) : m_dialogs(dialogs), m_notices(notices) {}
    void draw();

  private:
    void drawButtons();
    void drawFields();
    void drawLists();
    void drawSigns();
    void drawDialogs();
    void drawCanvas();

    Dialogs& m_dialogs;
    Notices& m_notices;

    std::string m_text = "Motor 1";
    std::string m_area = "Several\nlines";
    std::string m_search;
    double m_number = 12;
    double m_fraction = 0.5;
    std::string m_choice = "b";
    bool m_check = true;
    bool m_toggle = false;
    bool m_active = true;
    std::optional<ImU32> m_colour = IM_COL32(14, 116, 144, 255);
    std::optional<ImU32> m_optionalColour;
    TreeView m_tree;
    bool m_folderOpen = true;
    float m_split = 160;
    std::string m_answer = "-";
    std::shared_ptr<Progress> m_progress;
    CanvasView m_canvas;
};

} // namespace b2op::ui
