#include "ui/WidgetGallery.h"

#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"

#include <array>

namespace b2op::ui
{

void WidgetGallery::draw()
{
    ImGui::SetNextWindowSize({px(760), px(560)}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Widget gallery", nullptr, ImGuiWindowFlags_NoSavedSettings))
    {
        if (ImGui::BeginTabBar("pages"))
        {
            const auto page = [](const char* name, auto&& content) {
                if (ImGui::BeginTabItem(name))
                {
                    content();
                    ImGui::EndTabItem();
                }
            };
            page("Buttons", [&] { drawButtons(); });
            page("Fields", [&] { drawFields(); });
            page("Lists", [&] { drawLists(); });
            page("Signs", [&] { drawSigns(); });
            page("Dialogs", [&] { drawDialogs(); });
            page("Canvas", [&] { drawCanvas(); });
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

void WidgetGallery::drawButtons()
{
    beginToolbar("toolbar");
    iconButton("play", icons::kPlay, "Run", {.colour = palette().okText});
    iconButton("stop", icons::kSquare, "Stop", {.enabled = false});
    toolbarSeparator();
    if (iconButton("grid", icons::kGrid3x3, "Switch", {.active = m_active}))
        m_active = !m_active;
    toolbarRight(iconButtonWidth());
    iconButton("more", icons::kSettings, "At the right edge");
    endToolbar();

    for (const bool small : {false, true})
    {
        for (const bool enabled : {true, false})
        {
            ImGui::PushID(small * 2 + enabled);
            button("Default", {.small = small, .enabled = enabled});
            ImGui::SameLine();
            button("Primary", {.kind = ButtonKind::Primary, .icon = icons::kPlay, .small = small, .enabled = enabled});
            ImGui::SameLine();
            button("Danger", {.kind = ButtonKind::Danger, .icon = icons::kTrash2, .small = small, .enabled = enabled});
            ImGui::SameLine();
            button("Muted", {.kind = ButtonKind::Muted, .small = small, .enabled = enabled, .tooltip = "With a tip"});
            ImGui::PopID();
        }
    }
}

void WidgetGallery::drawFields()
{
    ImGui::BeginChild("fields", {px(280), 0});
    textField("Text", m_text,
              {.hint = "Name", .validate = [](const std::string& s) { return s.empty() ? "Must not be empty" : ""; }});
    textAreaField("Several lines", m_area);
    numberField("Whole number, 0 to 100", m_number, {.min = 0, .max = 100, .unit = "px"});
    numberField("Steps of a half", m_fraction, {.min = 0, .max = 10, .step = 0.5});
    const std::array<Option, 3> options{{{"a", "First"}, {"b", "Second"}, {"c", "Árvíztűrő"}}};
    selectField("Choice", m_choice, options);
    checkField("Check box", m_check);
    toggle("toggle", m_toggle);
    ImGui::SameLine();
    ImGui::TextUnformatted("Switch");
    colourField("Required colour", m_colour, true);
    colourField("Optional colour", m_optionalColour);
    searchField("search", m_search, "Search");
    ImGui::BeginDisabled();
    textField("Disabled", m_text);
    ImGui::EndDisabled();
    ImGui::EndChild();
}

void WidgetGallery::drawLists()
{
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGui::BeginChild("rows", {px(m_split), 0});
    const std::array<RowAction, 2> actions{{{icons::kPencil, "Rename"}, {icons::kTrash2, "Delete", false}}};
    RowLook plain{.icon = icons::kFile, .hint = "3 KB", .actions = actions};
    listRow("a", "main.py", plain);
    listRow("b", "selected.py", {.icon = icons::kFileCode, .selected = true});
    listRow("c", "Hub", {.icon = icons::kUsb, .iconColour = palette().okText, .detail = "USB, firmware 1.7.0"});
    listRow("d", "a very long name that does not fit into the list.py", {.icon = icons::kFile, .depth = 2});
    ImGui::EndChild();
    ImGui::SameLine();
    splitter("split", m_split, 80, 400);
    ImGui::SameLine();
    ImGui::BeginChild("tree");
    std::vector<TreeView::Row> rows{
        {.id = "src", .label = "src", .icon = icons::kFolder, .folder = true, .open = m_folderOpen}};
    if (m_folderOpen)
    {
        rows.push_back({.id = "src/main.py", .label = "main.py", .icon = icons::kFileCode, .depth = 1, .hint = "M"});
        rows.push_back({.id = "src/lib", .label = "lib", .icon = icons::kFolder, .depth = 1, .folder = true});
    }
    rows.push_back({.id = "README.md", .label = "README.md", .icon = icons::kFileText});
    const TreeView::Events events = m_tree.draw("gallery", rows);
    if (events.toggled == "src")
        m_folderOpen = !m_folderOpen;
    ImGui::Dummy({0, px(8)});
    for (const std::string* text : {&events.activated, &events.menu, &events.renamed, &events.dropped})
    {
        if (!text->empty())
            m_answer = *text + " " + events.newName + events.dropTarget;
    }
    ImGui::TextDisabled("Double click, F2, drag, right click: %s", m_answer.c_str());
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void WidgetGallery::drawSigns()
{
    sectionTitle("SECTION TITLE");
    richText("Text with <b>bold</b>, <i>emphasised</i> and <code>code()</code> parts, which is wrapped at the edge of "
             "the window: <code>/sd/&lt;name&gt;/</code>.<br/>A second line.");
    helpText("Smaller help text with <code>code</code>.");
    warningBox("Something needs <b>attention</b>.");
    badge("Neutral");
    ImGui::SameLine();
    badge("Accent", BadgeKind::Accent);
    ImGui::SameLine();
    badge("Good", BadgeKind::Good);
    ImGui::SameLine();
    badge("Bad", BadgeKind::Bad);
    ImGui::SameLine();
    spinner();
    progressBar(0.4f, px(200));
    ImGui::Dummy({0, px(4)});
    progressBar(std::nullopt, px(200));
    ImGui::BeginChild("note", {0, px(140)}, ImGuiChildFlags_Borders);
    emptyNote("Nothing here yet.", icons::kBox);
    ImGui::EndChild();
}

void WidgetGallery::drawDialogs()
{
    if (button("Message"))
        m_dialogs.message("Title", "A message with <b>markup</b>.", [this] { m_answer = "closed"; });
    if (button("Confirm"))
        m_dialogs.confirm(
            {.title = "Delete everything?", .body = "This cannot be undone.", .confirm = "Delete", .danger = true},
            [this](bool yes) { m_answer = yes ? "yes" : "no"; });
    if (button("Prompt"))
        m_dialogs.prompt({.title = "Rename",
                          .text = "main.py",
                          .validate = [](const std::string& s) { return s.empty() ? "Must not be empty" : ""; },
                          .selectStem = true},
                         [this](std::optional<std::string> text) { m_answer = text.value_or("cancelled"); });
    if (button("List"))
        m_dialogs.list("Choose one", "",
                       {{"a", "First", "With a detail", true}, {"b", "Second", "", false}, {"c", "Third", "", false}},
                       [this](std::optional<std::string> value) { m_answer = value.value_or("cancelled"); });
    if (button("Choice"))
        m_dialogs.choose("Conflict", "The file was changed elsewhere.",
                         {{"keep", "Keep mine"}, {"load", "Load the other one", ButtonKind::Primary}}, "keep",
                         [this](std::string value) { m_answer = std::move(value); });
    ImGui::Text("Answer: %s", m_answer.c_str());
    ImGui::Separator();
    for (const auto& [name, kind] : {std::pair{"Info", NoticeKind::Info},
                                     {"Success", NoticeKind::Success},
                                     {"Warning", NoticeKind::Warning},
                                     {"Error", NoticeKind::Error}})
    {
        if (button(name, {.small = true}))
            m_notices.show(kind, std::string(name) + ": a notice that is long enough for a second line.");
        ImGui::SameLine();
    }
    if (button(m_progress ? "End progress" : "Start progress", {.small = true}))
    {
        if (m_progress)
        {
            m_progress.reset();
        }
        else
        {
            m_progress = m_notices.startProgress("Uploading project");
            m_progress->setDetail("main.py");
            m_progress->setFraction(0.3f);
            m_progress->setCancel([this] { m_progress.reset(); });
        }
    }
}

void WidgetGallery::drawCanvas()
{
    beginToolbar("canvas toolbar");
    toolbarRight(zoomControlsWidth());
    if (zoomControls(m_canvas, "Fit"))
        m_canvas.fit({100, 100}, {400, 300});
    endToolbar();
    m_canvas.begin("canvas", {1200, 900});
    m_canvas.drawGrid(20, withAlpha(palette().dimText, 0.5f));
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(m_canvas.toScreen({100, 100}), m_canvas.toScreen({500, 400}), palette().activeBg,
                       8 * m_canvas.factor());
    draw.AddText(fonts().regular, kTextSize * m_canvas.factor(), m_canvas.toScreen({120, 120}), palette().text,
                 "100, 100 to 500, 400");
    m_canvas.end();
}

} // namespace b2op::ui
