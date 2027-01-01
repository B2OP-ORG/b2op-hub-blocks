// The shell around the editors: activity bar, sidebars and panel, and the panels in them.

#include "ui/Panels.h"

#include "i18n/Translations.h"
#include "settings/Schema.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <set>

namespace b2op::ui
{

using i18n::tr;

namespace
{

constexpr ImGuiWindowFlags kChromeFlags =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing |
    ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavFocus;

constexpr float kActivityButton = 40;
constexpr float kHeader = 30;
constexpr float kSectionHeader = 24;
constexpr float kMinSection = 40;
constexpr float kEdge = 4;
/// How far below its minimum a sidebar is dragged before it collapses.
constexpr float kCollapseBeyond = 60;

enum class Edge
{
    Left,
    Right,
    Top,
    Bottom,
};

ImGuiID menuId()
{
    return ImHashStr("##shell-menu");
}

ImVec2 topLeft(const ShellBox& box)
{
    return {box.x0, box.y0};
}

ImVec2 sizeOf(const ShellBox& box)
{
    return {std::max(box.width(), 1.0f), std::max(box.height(), 1.0f)};
}

/// Window for the frame of an area: header, tabs, borders. The panels go on top of it.
void beginChrome(const std::string& name, const ShellBox& box, ImU32 background)
{
    ImGui::SetNextWindowPos(topLeft(box));
    ImGui::SetNextWindowSize(sizeOf(box));
    ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, background);
    ImGui::Begin(name.c_str(), nullptr, kChromeFlags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
    // Areas appear later than panels that were elsewhere before: they must stay behind them.
    ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
}

bool rightClicked()
{
    return ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right);
}

/// Text centred vertically in the row from `y0` to `y1`.
void drawText(ImDrawList& draw, float x, float y0, float y1, ImU32 colour, const std::string& text)
{
    draw.AddText({x, std::floor((y0 + y1 - ImGui::GetFontSize()) / 2)}, colour, text.c_str());
}

std::string areaTitle(ShellArea area)
{
    switch (area)
    {
    case ShellArea::Primary:
        return tr("desktop.shell.primary");
    case ShellArea::Secondary:
        return tr("desktop.shell.secondary");
    case ShellArea::Panel:
        return tr("desktop.shell.panel");
    }
    return {};
}

template <std::size_t N>
std::size_t indexOf(const std::array<std::string_view, N>& values, std::string_view value)
{
    const auto found = std::ranges::find(values, value);
    return found == values.end() ? 0 : static_cast<std::size_t>(found - values.begin());
}

} // namespace

ShellMetrics PanelRegistry::metrics() const
{
    using namespace settings;
    constexpr std::array kPositions{PanelPosition::Bottom, PanelPosition::Top, PanelPosition::Left,
                                    PanelPosition::Right};
    constexpr std::array kAlignments{PanelAlignment::Center, PanelAlignment::Justify, PanelAlignment::Left,
                                     PanelAlignment::Right};
    return {.primaryLeft = m_settings.get(kSidebarSide) != "right",
            .position = kPositions.at(indexOf(values::kPanelPosition, m_settings.get(kPanelPosition))),
            .alignment = kAlignments.at(indexOf(values::kPanelAlignment, m_settings.get(kPanelAlignment))),
            .scale = scale(),
            .activityBar = px(42),
            .minSidebar = px(160),
            .minPanel = px(90),
            .minEditors = px(200),
            .defaultSidebar = px(270),
            .defaultPanel = px(190),
            .defaultPanelSide = px(360)};
}

std::string PanelRegistry::containerTitle(const ShellContainer& container) const
{
    const Panel* panel = container.views.empty() ? nullptr : find(container.views.front().id);
    return panel ? panel->title() : container.id;
}

const char* PanelRegistry::containerIcon(const ShellContainer& container) const
{
    const Panel* panel = container.views.empty() ? nullptr : find(container.views.front().id);
    return panel ? panel->icon() : icons::kSquare;
}

bool PanelRegistry::canEmpty(const ShellContainer& container) const
{
    const auto found = m_model.findContainer(container.id);
    return !found || found->first != ShellArea::Primary || !container.inBar() ||
           m_model.barContainers(ShellArea::Primary).size() > 1;
}

void PanelRegistry::layout()
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ShellBox work{viewport->WorkPos.x, viewport->WorkPos.y, viewport->WorkPos.x + viewport->WorkSize.x,
                        viewport->WorkPos.y + viewport->WorkSize.y};
    m_rects = m_model.rects(work, metrics());
}

void PanelRegistry::draw()
{
    m_frameViews.clear();
    m_zones.clear();
    drawActivityBar();
    for (const ShellArea area : kShellAreas)
    {
        if (!m_rects.of(area).empty() && m_model.activeContainer(area))
            drawArea(area);
    }
    drawViews();
    drawMenu();
    drawDrag();
}

// ── Activity bar ─────────────────────────────────────────────────────────────────────────

void PanelRegistry::drawActivityBar()
{
    const ShellBox& box = m_rects.activity;
    if (box.empty())
        return;
    const Palette& p = palette();
    const bool left = metrics().primaryLeft;
    beginChrome("###shell:activity", box, p.appBg);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float lineX = left ? box.x1 - 1 : box.x0;
    draw.AddRectFilled({lineX, box.y0}, {lineX + 1, box.y1}, p.border);

    const ShellContainer* active =
        m_model.isAreaShown(ShellArea::Primary) ? m_model.activeContainer(ShellArea::Primary) : nullptr;
    const auto button = [&](const char* id, const char* icon, float y, bool on) {
        ImGui::SetCursorScreenPos({box.x0, y});
        const bool pressed = ImGui::InvisibleButton(id, {box.width(), px(kActivityButton)});
        const bool hovered = ImGui::IsItemHovered();
        if (on)
        {
            const float x = left ? box.x0 : box.x1 - px(2);
            draw.AddRectFilled({x, y}, {x + px(2), y + px(kActivityButton)}, p.accent);
        }
        ImGui::PushFont(nullptr, 22);
        const float width = ImGui::CalcTextSize(icon).x;
        drawText(draw, std::floor(box.x0 + (box.width() - width) / 2), y, y + px(kActivityButton),
                 on || hovered ? p.text : p.dimText, icon);
        ImGui::PopFont();
        return pressed;
    };
    float y = box.y0 + px(4);
    const float gear = box.y1 - px(kActivityButton + 6);
    DropZone zone{.kind = DropZone::Kind::Bar, .area = ShellArea::Primary, .box = {box.x0, box.y0, box.x1, gear}};
    for (const ShellContainer* container : m_model.barContainers(ShellArea::Primary))
    {
        ImGui::PushID(container->id.c_str());
        if (button("icon", containerIcon(*container), y, container == active) && !isDragging())
        {
            m_model.clickContainer(container->id);
            ImGui::MarkIniSettingsDirty();
        }
        dragSource(Drag::What::Container, container->id);
        zone.items.push_back({container->id, y, y + px(kActivityButton)});
        if (!isDragging())
            tooltip(containerTitle(*container));
        if (rightClicked())
            openMenu({Menu::Kind::Activity, ShellArea::Primary, container->id});
        ImGui::PopID();
        y += px(kActivityButton);
    }
    m_zones.push_back(std::move(zone));
    if (button("settings", icons::kSettings, gear, false) && openSettings && !isDragging())
        openSettings();
    tooltip(tr("settings.title"));
    if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
        openMenu({Menu::Kind::Activity, ShellArea::Primary, {}});
    ImGui::End();
}

// ── Areas ────────────────────────────────────────────────────────────────────────────────

void PanelRegistry::drawArea(ShellArea area)
{
    const ShellBox& box = m_rects.of(area);
    beginChrome("###shell:" + std::string(areaName(area)), box, palette().panelBg);
    ImGui::PushID(std::string(areaName(area)).c_str());
    drawEdge(area, box);
    // The edge that resizes is not covered by panels.
    const ShellMetrics m = metrics();
    ShellBox content = box;
    const bool primaryLeft = m.primaryLeft;
    switch (area)
    {
    case ShellArea::Primary:
        if (primaryLeft)
            content.x1 -= px(kEdge);
        else
            content.x0 += px(kEdge);
        break;
    case ShellArea::Secondary:
        if (primaryLeft)
            content.x0 += px(kEdge);
        else
            content.x1 -= px(kEdge);
        break;
    case ShellArea::Panel:
        switch (m.position)
        {
        case PanelPosition::Bottom:
            content.y0 += px(kEdge);
            break;
        case PanelPosition::Top:
            content.y1 -= px(kEdge);
            break;
        case PanelPosition::Left:
            content.x1 -= px(kEdge);
            break;
        case PanelPosition::Right:
            content.x0 += px(kEdge);
            break;
        }
        break;
    }
    // In the primary sidebar its title takes drops as well; elsewhere the tabs take containers.
    const ShellBox dropBox = area == ShellArea::Primary ? content : ShellBox{};
    content.y0 += drawHeader(area, content);
    if (const ShellContainer* container = m_model.activeContainer(area))
        drawSections(area, *container, content, dropBox.empty() ? content : dropBox);
    ImGui::PopID();
    ImGui::End();
}

void PanelRegistry::drawEdge(ShellArea area, const ShellBox& box)
{
    const ShellMetrics m = metrics();
    Edge edge = Edge::Right;
    switch (area)
    {
    case ShellArea::Primary:
        edge = m.primaryLeft ? Edge::Right : Edge::Left;
        break;
    case ShellArea::Secondary:
        edge = m.primaryLeft ? Edge::Left : Edge::Right;
        break;
    case ShellArea::Panel:
        constexpr std::array kEdges{Edge::Top, Edge::Bottom, Edge::Right, Edge::Left};
        edge = kEdges.at(static_cast<std::size_t>(m.position));
        break;
    }
    const bool vertical = edge == Edge::Left || edge == Edge::Right;
    const float t = px(kEdge);
    ShellBox zone = box;
    switch (edge)
    {
    case Edge::Left:
        zone.x1 = box.x0 + t;
        break;
    case Edge::Right:
        zone.x0 = box.x1 - t;
        break;
    case Edge::Top:
        zone.y1 = box.y0 + t;
        break;
    case Edge::Bottom:
        zone.y0 = box.y1 - t;
        break;
    }
    ImGui::SetCursorScreenPos(topLeft(zone));
    ImGui::InvisibleButton("edge", sizeOf(zone));
    const bool held = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    if (held || hovered)
        ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    const Palette& p = palette();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float line = held || hovered ? px(2) : 1;
    const ImU32 colour = held || hovered ? p.accent : p.border;
    switch (edge)
    {
    case Edge::Left:
        draw.AddRectFilled({box.x0, box.y0}, {box.x0 + line, box.y1}, colour);
        break;
    case Edge::Right:
        draw.AddRectFilled({box.x1 - line, box.y0}, {box.x1, box.y1}, colour);
        break;
    case Edge::Top:
        draw.AddRectFilled({box.x0, box.y0}, {box.x1, box.y0 + line}, colour);
        break;
    case Edge::Bottom:
        draw.AddRectFilled({box.x0, box.y1 - line}, {box.x1, box.y1}, colour);
        break;
    }

    ShellAreaState& state = m_model.area(area);
    const bool side = area == ShellArea::Panel && vertical;
    float& size = side ? state.sideSize : state.size;
    const float minimum = area == ShellArea::Panel ? m.minPanel : m.minSidebar;
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        size = 0;
        ImGui::MarkIniSettingsDirty();
    }
    if (ImGui::IsItemActivated())
    {
        m_edgeWanted = vertical ? box.width() : box.height();
        m_edgeStart = size;
    }
    if (held && (ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0))
    {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        switch (edge)
        {
        case Edge::Left:
            m_edgeWanted = box.x1 - mouse.x;
            break;
        case Edge::Right:
            m_edgeWanted = mouse.x - box.x0;
            break;
        case Edge::Top:
            m_edgeWanted = box.y1 - mouse.y;
            break;
        case Edge::Bottom:
            m_edgeWanted = mouse.y - box.y0;
            break;
        }
        size = std::max(m_edgeWanted, minimum) / m.scale;
        ImGui::MarkIniSettingsDirty();
    }
    // Let go far below the minimum: the area collapses, with the size it had before.
    if (ImGui::IsItemDeactivated() && m_edgeWanted < minimum - px(kCollapseBeyond))
    {
        size = m_edgeStart;
        state.visible = false;
        ImGui::MarkIniSettingsDirty();
    }
}

float PanelRegistry::drawHeader(ShellArea area, const ShellBox& box)
{
    const float height = px(kHeader);
    const ShellBox header{box.x0, box.y0, box.x1, std::min(box.y1, box.y0 + height)};
    const Palette& p = palette();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled({header.x0, header.y1 - 1}, {header.x1, header.y1}, p.border);
    if (area != ShellArea::Primary)
    {
        drawTabs(area, header);
        return height;
    }
    const ShellContainer* container = m_model.activeContainer(area);
    if (!container)
        return height;
    const ShellView* single = container->openCount() == 1 ? container->firstOpen() : nullptr;
    const Panel* panel = single ? find(single->id) : nullptr;
    const std::string title = panel ? panel->title() : containerTitle(*container);

    const float more = iconButtonWidth();
    ImGui::SetCursorScreenPos(topLeft(header));
    ImGui::InvisibleButton("header", {std::max(1.0f, header.width() - more - px(8)), height});
    dragSource(Drag::What::Container, container->id);
    if (rightClicked())
        openMenu({Menu::Kind::Container, area, container->id});
    ImGui::PushFont(fonts().bold, kSmallTextSize);
    drawText(draw, header.x0 + px(12), header.y0, header.y1, p.dimText,
             fitText(title, header.width() - more - px(24)));
    ImGui::PopFont();
    ImGui::SetCursorScreenPos({header.x1 - more - px(6), header.y0 + (height - px(24)) / 2});
    if (iconButton("more", icons::kEllipsis, tr("desktop.shell.more")))
        openMenu({Menu::Kind::Container, area, container->id});
    return height;
}

void PanelRegistry::drawTabs(ShellArea area, const ShellBox& box)
{
    const Palette& p = palette();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const std::vector<const ShellContainer*> bar = m_model.barContainers(area);
    const ShellContainer* active = m_model.activeContainer(area);
    const bool closeButtons = m_settings.get(settings::kPanelCloseButtons);
    const int buttonCount = area == ShellArea::Panel ? 3 : 2;
    const float buttons = iconButtonWidth() * static_cast<float>(buttonCount) + px(10);
    const float available = box.width() - buttons - px(4);
    const float pad = px(10);
    const float gap = px(6);
    const float close = closeButtons ? px(20) : 0;

    // Automatic labels: names while every tab fits with its name.
    float full = 0;
    for (const ShellContainer* container : bar)
        full += pad * 2 + ImGui::CalcTextSize(containerIcon(*container)).x + gap +
                ImGui::CalcTextSize(containerTitle(*container).c_str()).x + close;
    const bool namesFit = full <= available;

    float x = box.x0 + px(4);
    DropZone zone{.kind = DropZone::Kind::Bar,
                  .area = area,
                  .box = {box.x0, box.y0, box.x1 - buttons, box.y1},
                  .horizontal = true};
    for (const ShellContainer* container : bar)
    {
        ImGui::PushID(container->id.c_str());
        const std::string title = containerTitle(*container);
        const char* icon = containerIcon(*container);
        const PanelLabel look = label(container->views.front().id);
        const bool named = look == PanelLabel::Name || (look == PanelLabel::Auto && namesFit);
        const float iconWidth = ImGui::CalcTextSize(icon).x;
        const float width = pad * 2 + iconWidth + (named ? gap + ImGui::CalcTextSize(title.c_str()).x : 0) + close;
        const bool on = container == active;
        ImGui::SetCursorScreenPos({x, box.y0});
        ImGui::SetNextItemAllowOverlap();
        if (ImGui::InvisibleButton("tab", {width, box.height()}) && !isDragging())
        {
            m_model.activate(container->id);
            ImGui::MarkIniSettingsDirty();
        }
        dragSource(Drag::What::Container, container->id);
        zone.items.push_back({container->id, x, x + width});
        const bool hovered = ImGui::IsItemHovered();
        if (!named && !isDragging())
            tooltip(title);
        if (rightClicked())
            openMenu({Menu::Kind::Container, area, container->id});
        if (hovered && !on)
            draw.AddRectFilled({x, box.y0}, {x + width, box.y1 - 1}, p.hoverBg);
        if (on)
            draw.AddRectFilled({x + px(4), box.y1 - px(2)}, {x + width - px(4), box.y1}, p.accent);
        const ImU32 colour = on || hovered ? p.text : p.dimText;
        drawText(draw, x + pad, box.y0, box.y1, colour, icon);
        if (named)
            drawText(draw, x + pad + iconWidth + gap, box.y0, box.y1, colour, title);
        if (closeButtons)
        {
            const float cx = x + width - pad - px(14);
            ImGui::SetCursorScreenPos({cx, box.y0 + (box.height() - px(18)) / 2});
            if (ImGui::InvisibleButton("close", {px(18), px(18)}) && canEmpty(*container))
            {
                m_model.hideContainer(container->id);
                ImGui::MarkIniSettingsDirty();
            }
            const bool overClose = ImGui::IsItemHovered();
            if (overClose)
                draw.AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), p.hoverBg, px(3));
            if (on || hovered || overClose)
            {
                const float w = ImGui::CalcTextSize(icons::kX).x;
                const ImVec2 min = ImGui::GetItemRectMin();
                drawText(draw, std::floor(min.x + (px(18) - w) / 2), min.y, min.y + px(18), p.dimText, icons::kX);
            }
            tooltip(tr("sidebar.hideTab", {{"tab", title}}));
        }
        ImGui::PopID();
        x += width;
    }

    m_zones.push_back(std::move(zone));
    float bx = box.x1 - buttons + px(4);
    const float by = box.y0 + (box.height() - px(24)) / 2;
    ImGui::SetCursorScreenPos({bx, by});
    if (active && iconButton("more", icons::kEllipsis, tr("desktop.shell.more")))
        openMenu({Menu::Kind::Container, area, active->id});
    bx += iconButtonWidth();
    if (area == ShellArea::Panel)
    {
        const bool maximised = m_model.area(area).maximised;
        ImGui::SetCursorScreenPos({bx, by});
        if (iconButton("maximise", maximised ? icons::kMinimize2 : icons::kMaximize2,
                       tr(maximised ? "desktop.shell.restorePanel" : "desktop.shell.maximisePanel")))
            toggleMaximised();
        bx += iconButtonWidth();
    }
    ImGui::SetCursorScreenPos({bx, by});
    if (iconButton("hide", icons::kX, tr(area == ShellArea::Panel ? "desktop.shell.hidePanel" : "desktop.shell.hideSecondary")))
        toggleArea(area);
    // Right-click beside the tabs.
    if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
        ImGui::GetIO().MousePos.y < box.y1)
        openMenu({Menu::Kind::Area, area, {}});
}

void PanelRegistry::drawSections(ShellArea area, const ShellContainer& container, const ShellBox& box,
                                 const ShellBox& dropBox)
{
    const ShellMetrics m = metrics();
    const bool horizontal =
        area == ShellArea::Panel && (m.position == PanelPosition::Bottom || m.position == PanelPosition::Top);
    const float minBody = px(kMinSection);
    const std::vector<ShellSection> sections =
        ShellModel::sections(container, box, px(kSectionHeader), minBody, horizontal);
    const Palette& p = palette();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const std::string containerId = container.id;
    std::optional<std::pair<std::size_t, float>> resize;
    DropZone drop{.kind = DropZone::Kind::Views,
                  .area = area,
                  .box = dropBox,
                  .container = containerId,
                  .horizontal = horizontal};

    for (std::size_t i = 0; i < sections.size(); ++i)
    {
        const ShellSection& section = sections[i];
        {
            // The whole section, header and body, along the direction of the list.
            const ShellBox& h = section.header.empty() ? section.body : section.header;
            const ShellBox& end = section.body.empty() ? section.header : section.body;
            const bool first = i == 0;
            const bool last = i + 1 == sections.size();
            drop.items.push_back({section.view, horizontal ? (first ? dropBox.x0 : h.x0) : (first ? dropBox.y0 : h.y0),
                                  horizontal ? (last ? dropBox.x1 : end.x1) : (last ? dropBox.y1 : end.y1)});
        }
        ShellBox body = section.body;
        const float t = px(kEdge);
        if (!section.header.empty())
        {
            const ShellBox& h = section.header;
            ImGui::PushID(section.view.c_str());
            ImGui::SetCursorScreenPos(topLeft(h));
            ImGui::SetNextItemAllowOverlap();
            if (ImGui::InvisibleButton("header", sizeOf(h)) && !horizontal && !isDragging())
            {
                m_model.toggleCollapsed(section.view);
                ImGui::MarkIniSettingsDirty();
            }
            dragSource(Drag::What::View, section.view);
            const bool hovered = ImGui::IsItemHovered();
            if (rightClicked())
                openMenu({Menu::Kind::View, area, section.view});
            draw.AddRectFilled(topLeft(h), {h.x1, h.y1}, hovered ? p.hoverBg : p.panelAltBg);
            if (i > 0)
            {
                if (horizontal)
                    draw.AddRectFilled({h.x0, h.y0}, {h.x0 + 1, box.y1}, p.border);
                else
                    draw.AddRectFilled({h.x0, h.y0}, {h.x1, h.y0 + 1}, p.border);
            }
            float x = h.x0 + px(horizontal && i > 0 ? 10 : 6);
            if (!horizontal)
            {
                const char* chevron = section.body.empty() ? icons::kChevronRight : icons::kChevronDown;
                drawText(draw, x, h.y0, h.y1, p.dimText, chevron);
                x += ImGui::CalcTextSize(chevron).x + px(4);
            }
            const Panel* panel = find(section.view);
            ImGui::PushFont(fonts().bold, kSmallTextSize);
            drawText(draw, x, h.y0, h.y1, hovered ? p.text : p.dimText,
                     fitText(panel ? panel->title() : section.view, h.x1 - x - px(6)));
            ImGui::PopFont();

            // The border before this section, on its header, moves it.
            if (i > 0)
            {
                const ShellBox zone = horizontal ? ShellBox{h.x0, h.y0, h.x0 + t, box.y1} : ShellBox{h.x0, h.y0, h.x1, h.y0 + t};
                std::size_t before = i - 1;
                while (!horizontal && before > 0 && sections[before].body.empty())
                    --before;
                if (horizontal || !sections[before].body.empty())
                {
                    ImGui::SetCursorScreenPos(topLeft(zone));
                    ImGui::InvisibleButton("border", sizeOf(zone));
                    if (ImGui::IsItemActive() || ImGui::IsItemHovered())
                        ImGui::SetMouseCursor(horizontal ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
                    if (ImGui::IsItemActive())
                    {
                        const float delta = horizontal ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y;
                        if (delta != 0)
                            resize = std::pair{before, delta};
                    }
                }
            }
            ImGui::PopID();
            // Beside a border, the panel leaves room to grab it.
            if (horizontal && i > 0)
                body.x0 += t;
        }
        if (!body.empty())
            m_frameViews.emplace_back(section.view, body);
    }
    m_zones.push_back(std::move(drop));
    if (resize)
    {
        if (ShellContainer* target = m_model.container(containerId))
        {
            ShellModel::resizeSections(*target, sections, resize->first, resize->second, minBody, horizontal);
            ImGui::MarkIniSettingsDirty();
        }
    }
}

// ── Panels ───────────────────────────────────────────────────────────────────────────────

void PanelRegistry::drawViews()
{
    m_drawn.clear();
    for (const auto& [id, box] : m_frameViews)
    {
        Entry* e = entry(id);
        if (!e || !m_drawn.insert(id).second)
            continue;
        Panel& panel = *e->panel;
        if (std::exchange(e->focus, false))
            ImGui::SetNextWindowFocus();
        e->floating = false;
        ImGui::SetNextWindowPos(topLeft(box));
        ImGui::SetNextWindowSize(sizeOf(box));
        ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        const bool visible =
            ImGui::Begin(windowName(panel).c_str(), nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus |
                             ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::PopStyleVar(3);
        if (e->visible && !visible)
            panel.hidden();
        e->visible = visible;
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
            m_undo.focus(panel.undoScope());
        if (visible)
            panel.draw();
        ImGui::End();
    }
    drawFloating();
    for (Entry& e : m_entries)
    {
        if (m_drawn.contains(e.panel->id()))
            continue;
        e.floating = false;
        if (std::exchange(e.visible, false))
            e.panel->hidden();
    }
}

ShellBox PanelRegistry::workBox() const
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    return {viewport->WorkPos.x, viewport->WorkPos.y, viewport->WorkPos.x + viewport->WorkSize.x,
            viewport->WorkPos.y + viewport->WorkSize.y};
}

void PanelRegistry::drawFloating()
{
    const ShellBox work = workBox();
    const float s = scale();
    std::vector<std::string> ids;
    for (const ShellView* view : m_model.floatingViews())
        ids.push_back(view->id);
    for (const std::string& id : ids)
    {
        Entry* e = entry(id);
        const ShellView* view = m_model.view(id);
        if (!e || !view || !m_drawn.insert(id).second)
            continue;
        Panel& panel = *e->panel;
        // Placed from the layout when it begins to float; from then on the user moves it.
        const bool placing = !e->floating;
        if (placing)
        {
            float width = std::max(view->floatWidth * s, px(160));
            float height = std::max(view->floatHeight * s, px(100));
            width = std::min(width, std::max(px(160), work.width()));
            height = std::min(height, std::max(px(100), work.height()));
            // Its title bar stays where the mouse reaches it.
            const float x = std::clamp(work.x0 + view->floatX * s, work.x0 - width + px(80), work.x1 - px(80));
            const float y = std::clamp(work.y0 + view->floatY * s, work.y0, std::max(work.y0, work.y1 - px(40)));
            ImGui::SetNextWindowPos({x, y});
            ImGui::SetNextWindowSize({width, height});
        }
        if (std::exchange(e->focus, false))
            ImGui::SetNextWindowFocus();
        ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
        ImGui::SetNextWindowSizeConstraints({px(160), px(100)}, {FLT_MAX, FLT_MAX});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        bool open = true;
        const bool visible = ImGui::Begin(windowName(panel).c_str(), &open,
                                          ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                              ImGuiWindowFlags_NoDocking);
        ImGui::PopStyleVar();
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (placing)
            ImGui::BringWindowToDisplayFront(window);
        e->floating = true;

        // Moved by its title bar: a drop on a container docks it.
        if (!m_drag.active && ImGui::GetCurrentContext()->MovingWindow == window &&
            ImGui::IsMouseDragging(ImGuiMouseButton_Left, px(6)))
            m_drag = {.what = Drag::What::View, .id = id, .active = true, .window = true};
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        if (ImGui::IsWindowHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
            window->TitleBarRect().Contains(mouse))
            openMenu({Menu::Kind::View, ShellArea::Primary, id});

        const ShellBox now{(window->Pos.x - work.x0) / s, (window->Pos.y - work.y0) / s,
                           (window->Pos.x + window->Size.x - work.x0) / s, (window->Pos.y + window->Size.y - work.y0) / s};
        if (!placing && (std::abs(now.x0 - view->floatX) > 0.5f || std::abs(now.y0 - view->floatY) > 0.5f ||
                         std::abs(now.width() - view->floatWidth) > 0.5f ||
                         std::abs(now.height() - view->floatHeight) > 0.5f))
        {
            m_model.setFloatBox(id, now);
            ImGui::MarkIniSettingsDirty();
        }

        if (e->visible && !visible)
            panel.hidden();
        e->visible = visible;
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
            m_undo.focus(panel.undoScope());
        if (visible)
            panel.draw();
        ImGui::End();
        if (!open)
        {
            m_model.setOpen(id, false);
            ImGui::MarkIniSettingsDirty();
        }
    }
}

ShellBox PanelRegistry::floatBoxAt(std::string_view id, float mouseX, float mouseY) const
{
    const ShellBox work = workBox();
    const float s = scale();
    const ShellView* view = m_model.view(id);
    const float width = view && view->floatWidth > 0 ? view->floatWidth : 360;
    const float height = view && view->floatHeight > 0 ? view->floatHeight : 420;
    const float x = (mouseX - work.x0) / s - width / 2;
    const float y = (mouseY - work.y0) / s - 14;
    return {x, y, x + width, y + height};
}

std::string PanelRegistry::floatable() const
{
    if (m_drag.window)
        return {};
    if (m_drag.what == Drag::What::View)
        return m_drag.id;
    const ShellContainer* container = m_model.container(m_drag.id);
    if (container && container->openCount() == 1)
        return container->firstOpen()->id;
    return {};
}

void PanelRegistry::floatView(std::string_view id)
{
    const ShellView* view = m_model.view(id);
    if (!view)
        return;
    ShellBox box{view->floatX, view->floatY, view->floatX + view->floatWidth, view->floatY + view->floatHeight};
    if (view->floatWidth <= 0)
    {
        // In the middle of the editors.
        const ShellBox& e = m_rects.editors;
        const ShellBox work = workBox();
        const float s = scale();
        const float x = ((e.x0 + e.x1) / 2 - work.x0) / s - 180;
        const float y = ((e.y0 + e.y1) / 2 - work.y0) / s - 210;
        box = {x, std::max(0.0f, y), x + 360, std::max(0.0f, y) + 420};
    }
    m_model.floatView(id, box);
    if (Entry* e = entry(id))
        e->focus = true;
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::dockView(std::string_view id)
{
    m_model.dockView(id);
    if (Entry* e = entry(id))
        e->focus = true;
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::focusArea(ShellArea area)
{
    if (!m_model.isAreaShown(area))
        toggleArea(area);
    const ShellContainer* container = m_model.activeContainer(area);
    if (const ShellView* view = container ? container->firstOpen() : nullptr)
        show(view->id);
}

// ── Drag and drop ────────────────────────────────────────────────────────────────────────

void PanelRegistry::dragSource(Drag::What what, const std::string& id)
{
    if (!m_drag.active && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, px(6)))
        m_drag = {.what = what, .id = id, .active = true};
}

void PanelRegistry::addEdgeZones()
{
    const ShellMetrics m = metrics();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ShellBox work{viewport->WorkPos.x, viewport->WorkPos.y, viewport->WorkPos.x + viewport->WorkSize.x,
                        viewport->WorkPos.y + viewport->WorkSize.y};
    const float t = px(28);
    std::optional<ShellBox> secondary;
    if (!m_model.isAreaShown(ShellArea::Secondary))
    {
        secondary = m.primaryLeft ? ShellBox{work.x1 - t, work.y0, work.x1, work.y1}
                                  : ShellBox{work.x0, work.y0, work.x0 + t, work.y1};
        m_zones.push_back({.kind = DropZone::Kind::Area, .area = ShellArea::Secondary, .box = *secondary});
    }
    if (m_model.isAreaShown(ShellArea::Panel))
        return;
    const ShellBox& e = m_rects.editors;
    ShellBox box = e;
    switch (m.position)
    {
    case PanelPosition::Bottom:
        box.y0 = e.y1 - t;
        break;
    case PanelPosition::Top:
        box.y1 = e.y0 + t;
        break;
    case PanelPosition::Left:
        box.x1 = e.x0 + t;
        break;
    case PanelPosition::Right:
        box.x0 = e.x1 - t;
        break;
    }
    // Not under the zone of the secondary sidebar.
    if (secondary && box.x0 < secondary->x1 && box.x1 > secondary->x0)
    {
        const bool across = m.position == PanelPosition::Bottom || m.position == PanelPosition::Top;
        const float shift = m.primaryLeft ? -t : t;
        if (across)
            (m.primaryLeft ? box.x1 : box.x0) = m.primaryLeft ? secondary->x0 : secondary->x1;
        else
        {
            box.x0 += shift;
            box.x1 += shift;
        }
    }
    m_zones.push_back({.kind = DropZone::Kind::Area, .area = ShellArea::Panel, .box = box});
}

std::size_t PanelRegistry::dropSlot(const DropZone& zone, float along)
{
    std::size_t slot = 0;
    for (std::size_t i = 0; i < zone.items.size(); ++i)
    {
        if (along > (zone.items[i].from + zone.items[i].to) / 2)
            slot = i + 1;
    }
    return slot;
}

std::size_t PanelRegistry::dropIndex(const DropZone& zone, std::size_t slot) const
{
    std::vector<std::string> ids;
    if (zone.kind == DropZone::Kind::Views)
    {
        if (const ShellContainer* container = m_model.container(zone.container))
        {
            for (const ShellView& view : container->views)
                ids.push_back(view.id);
        }
    }
    else
    {
        for (const ShellContainer& container : m_model.area(zone.area).containers)
            ids.push_back(container.id);
    }
    const auto position = [&](const std::string& id) {
        return static_cast<std::size_t>(std::ranges::find(ids, id) - ids.begin());
    };
    if (zone.kind == DropZone::Kind::Area || zone.items.empty())
        return ids.size();
    if (slot < zone.items.size())
        return position(zone.items[slot].id);
    return std::min(ids.size(), position(zone.items.back().id) + 1);
}

void PanelRegistry::drop(const DropZone& zone, std::size_t index)
{
    const std::string& id = m_drag.id;
    if (zone.kind == DropZone::Kind::Float)
    {
        const std::string view = floatable();
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        m_model.floatView(view, floatBoxAt(view, mouse.x, mouse.y));
        if (Entry* e = entry(view))
            e->focus = true;
        ImGui::MarkIniSettingsDirty();
        return;
    }
    if (m_drag.what == Drag::What::Container)
    {
        if (zone.kind == DropZone::Kind::Views)
            m_model.mergeContainer(id, zone.container, index);
        else
            m_model.moveContainer(id, zone.area, index);
    }
    else if (zone.kind == DropZone::Kind::Views)
        m_model.moveView(id, zone.container, index);
    else if (const std::optional<ShellModel::Place> place = m_model.find(id))
    {
        // Alone in its container: the container itself moves, and keeps its name.
        const ShellContainer& container = m_model.area(place->area).containers[place->container];
        if (container.views.size() == 1)
            m_model.moveContainer(std::string(container.id), zone.area, index);
        else
            m_model.newContainer(id, zone.area, index);
    }
    if (m_drag.what == Drag::What::View)
    {
        // A floating panel dropped on a bar whose container moved with it.
        if (const ShellView* view = m_model.view(id); view && view->floating)
            m_model.dockView(id);
        if (Entry* e = entry(id))
            e->focus = true;
    }
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::drawDrag()
{
    if (!m_drag.active)
        return;
    // ImGui moves a floating window until the button is up; Escape does not stop that.
    if (!m_drag.window && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        m_drag = {};
        return;
    }
    addEdgeZones();
    const std::string floating = floatable();
    if (!floating.empty() && !m_rects.editors.empty())
        m_zones.push_back({.kind = DropZone::Kind::Float, .box = m_rects.editors});
    const Palette& p = palette();
    ImDrawList& draw = *ImGui::GetForegroundDrawList(ImGui::GetMainViewport());
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const auto inside = [&](const ShellBox& box) {
        return mouse.x >= box.x0 && mouse.x < box.x1 && mouse.y >= box.y0 && mouse.y < box.y1;
    };

    // The zones at the edge lie over the others.
    const DropZone* target = nullptr;
    for (const DropZone& zone : m_zones)
    {
        if (zone.kind == DropZone::Kind::Area && inside(zone.box))
            target = &zone;
    }
    for (const DropZone& zone : m_zones)
    {
        if (!target && zone.kind != DropZone::Kind::Area && zone.kind != DropZone::Kind::Float &&
            !zone.box.empty() && inside(zone.box))
            target = &zone;
    }
    for (const DropZone& zone : m_zones)
    {
        if (!target && zone.kind == DropZone::Kind::Float && inside(zone.box))
            target = &zone;
    }
    // A container does not go into itself.
    if (target && m_drag.what == Drag::What::Container && target->kind == DropZone::Kind::Views &&
        target->container == m_drag.id)
        target = nullptr;

    for (const DropZone& zone : m_zones)
    {
        if (zone.kind != DropZone::Kind::Area)
            continue;
        const bool on = &zone == target;
        draw.AddRectFilled(topLeft(zone.box), {zone.box.x1, zone.box.y1}, withAlpha(p.accent, on ? 0.45f : 0.18f));
        draw.AddRect(topLeft(zone.box), {zone.box.x1, zone.box.y1}, withAlpha(p.accent, on ? 1.0f : 0.5f));
    }
    std::size_t slot = 0;
    if (target && target->kind == DropZone::Kind::Float)
    {
        // Where the window will be.
        const ShellBox work = workBox();
        const float s = scale();
        const ShellBox box = floatBoxAt(floating, mouse.x, mouse.y);
        const ImVec2 min{work.x0 + box.x0 * s, work.y0 + box.y0 * s};
        const ImVec2 max{work.x0 + box.x1 * s, work.y0 + box.y1 * s};
        draw.AddRectFilled(min, max, withAlpha(p.accent, 0.15f), px(4));
        draw.AddRect(min, max, withAlpha(p.accent, 0.8f), px(4));
    }
    else if (target && target->kind != DropZone::Kind::Area)
    {
        const ShellBox& box = target->box;
        slot = dropSlot(*target, target->horizontal ? mouse.x : mouse.y);
        if (target->kind == DropZone::Kind::Views)
            draw.AddRectFilled(topLeft(box), {box.x1, box.y1}, withAlpha(p.accent, 0.12f));
        if (!target->items.empty())
        {
            const auto& items = target->items;
            const float at = slot == 0 ? items.front().from : slot == items.size() ? items.back().to : items[slot].from;
            const float half = px(1);
            if (target->horizontal)
            {
                const float x = std::clamp(at, box.x0 + half, box.x1 - half);
                draw.AddRectFilled({x - half, box.y0}, {x + half, box.y1}, p.accent);
            }
            else
            {
                const float y = std::clamp(at, box.y0 + half, box.y1 - half);
                draw.AddRectFilled({box.x0, y - half}, {box.x1, y + half}, p.accent);
            }
        }
    }

    if (m_drag.window)
    {
        // The window itself shows what is dragged.
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            if (target)
                drop(*target, dropIndex(*target, slot));
            m_drag = {};
        }
        return;
    }
    // What is being dragged, beside the mouse.
    std::string label;
    if (m_drag.what == Drag::What::View)
    {
        if (const Panel* panel = find(m_drag.id))
            label = std::string(panel->icon()) + "  " + panel->title();
    }
    else if (const ShellContainer* container = m_model.container(m_drag.id))
        label = std::string(containerIcon(*container)) + "  " + containerTitle(*container);
    const ImVec2 size = ImGui::CalcTextSize(label.c_str());
    // Beside the mouse, but inside the window.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImVec2 at{mouse.x + px(14), mouse.y + px(14)};
    if (at.x + size.x + px(16) > viewport->Pos.x + viewport->Size.x)
        at.x = mouse.x - px(14) - size.x - px(16);
    if (at.y + size.y + px(8) > viewport->Pos.y + viewport->Size.y)
        at.y = mouse.y - px(14) - size.y - px(8);
    draw.AddRectFilled(at, {at.x + size.x + px(16), at.y + size.y + px(8)}, p.panelAltBg, px(4));
    draw.AddRect(at, {at.x + size.x + px(16), at.y + size.y + px(8)}, p.border, px(4));
    draw.AddText({at.x + px(8), at.y + px(4)}, p.text, label.c_str());
    ImGui::SetMouseCursor(target ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_NotAllowed);

    if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
        return;
    if (target)
        drop(*target, dropIndex(*target, slot));
    m_drag = {};
}

// ── Menus ────────────────────────────────────────────────────────────────────────────────

void PanelRegistry::openMenu(Menu menu)
{
    m_menu = std::move(menu);
    ImGui::OpenPopupEx(menuId());
}

void PanelRegistry::drawMenu()
{
    if (!ImGui::BeginPopupEx(menuId(), ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings))
        return;
    const Menu menu = m_menu;
    switch (menu.kind)
    {
    case Menu::Kind::None:
        break;
    case Menu::Kind::Activity:
        if (!menu.id.empty())
        {
            containerItems(menu.id, true);
            ImGui::Separator();
        }
        areaItems(ShellArea::Primary);
        break;
    case Menu::Kind::Area:
        areaItems(menu.area);
        break;
    case Menu::Kind::Container:
        containerItems(menu.id, false);
        ImGui::Separator();
        areaItems(menu.area);
        break;
    case Menu::Kind::View:
        viewItems(menu.id);
        break;
    }
    ImGui::EndPopup();
}

void PanelRegistry::containerItems(const std::string& id, bool inActivityBar)
{
    const ShellContainer* container = m_model.container(id);
    const auto place = m_model.findContainer(id);
    if (!container || !place)
        return;
    const ShellArea area = place->first;
    const std::string title = containerTitle(*container);
    bool changed = false;

    if (container->views.size() > 1)
    {
        ImGui::TextDisabled("%s", tr("desktop.shell.views").c_str());
        const bool last = container->openCount() == 1 && !canEmpty(*container);
        for (const ShellView& view : container->views)
        {
            const Panel* panel = find(view.id);
            if (!panel)
                continue;
            const std::string label = std::string(panel->icon()) + "  " + panel->title() + "###view:" + view.id;
            if (ImGui::MenuItem(label.c_str(), nullptr, view.open, !(view.open && (last || !panel->canClose()))))
            {
                m_model.setOpen(view.id, !view.open);
                changed = true;
                break;
            }
        }
        ImGui::Separator();
    }

    const std::vector<const ShellContainer*> bar = m_model.barContainers(area);
    const auto inBar = std::ranges::find(bar, container);
    const std::ptrdiff_t index = inBar - bar.begin();
    if (inBar != bar.end())
    {
        const bool vertical = inActivityBar || area == ShellArea::Primary;
        if (ImGui::MenuItem(tr(vertical ? "sidebar.moveUp" : "desktop.shell.moveLeft").c_str(), nullptr, false,
                            index > 0))
        {
            m_model.moveContainerBy(id, -1);
            changed = true;
        }
        if (ImGui::MenuItem(tr(vertical ? "sidebar.moveDown" : "desktop.shell.moveRight").c_str(), nullptr, false,
                            index + 1 < static_cast<std::ptrdiff_t>(bar.size())))
        {
            m_model.moveContainerBy(id, 1);
            changed = true;
        }
    }
    if (ImGui::BeginMenu(tr("desktop.shell.moveTo").c_str()))
    {
        for (const ShellArea to : kShellAreas)
        {
            const bool allowed = to != area && canEmpty(*container);
            if (ImGui::MenuItem((areaTitle(to) + "###to:" + std::string(areaName(to))).c_str(), nullptr, false,
                                allowed))
            {
                m_model.moveContainer(id, to, m_model.area(to).containers.size());
                changed = true;
            }
        }
        ImGui::EndMenu();
    }
    if (area != ShellArea::Primary && ImGui::BeginMenu(tr("desktop.panels.label").c_str()))
    {
        const std::string& lead = container->views.front().id;
        const PanelLabel current = label(lead);
        const auto choice = [&](PanelLabel value, std::string_view key) {
            if (ImGui::MenuItem(tr(key).c_str(), nullptr, current == value))
                setLabel(lead, value);
        };
        choice(PanelLabel::Auto, "desktop.panels.labelAuto");
        choice(PanelLabel::IconOnly, "desktop.panels.labelIcon");
        choice(PanelLabel::Name, "desktop.panels.labelName");
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem(tr("sidebar.hideTab", {{"tab", title}}).c_str(), nullptr, false, canEmpty(*container)))
        changed = m_model.hideContainer(id);
    if (changed)
        ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::areaItems(ShellArea area)
{
    using namespace settings;
    bool changed = false;
    bool hidden = false;
    for (const ShellContainer& container : m_model.area(area).containers)
    {
        if (container.inBar())
            continue;
        hidden = true;
        const std::string label = tr("sidebar.showTab", {{"tab", containerTitle(container)}}) + "###show:" + container.id;
        if (ImGui::MenuItem(label.c_str()))
        {
            m_model.showContainer(container.id);
            changed = true;
        }
    }
    if (hidden)
        ImGui::Separator();
    ShellAreaState& state = m_model.area(area);
    switch (area)
    {
    case ShellArea::Primary:
    {
        const bool left = m_settings.get(kSidebarSide) != "right";
        if (ImGui::MenuItem(tr(left ? "sidebar.moveRight" : "sidebar.moveLeft").c_str()))
            switchSide();
        if (ImGui::MenuItem(tr("settings.sidebar.resetWidth").c_str()))
        {
            state.size = 0;
            changed = true;
        }
        if (ImGui::MenuItem(tr(m_model.isAreaShown(area) ? "sidebar.collapse" : "sidebar.expand").c_str()))
            toggleArea(area);
        break;
    }
    case ShellArea::Secondary:
        if (ImGui::MenuItem(tr("settings.sidebar.resetWidth").c_str()))
        {
            state.size = 0;
            changed = true;
        }
        if (ImGui::MenuItem(tr("desktop.shell.hideSecondary").c_str()))
            toggleArea(area);
        break;
    case ShellArea::Panel:
    {
        constexpr std::array kPositionKeys{"desktop.shell.bottom", "desktop.shell.top", "desktop.shell.left",
                                           "desktop.shell.right"};
        constexpr std::array kAlignmentKeys{"desktop.shell.center", "desktop.shell.justify", "desktop.shell.left",
                                            "desktop.shell.right"};
        const std::string_view position = m_settings.get(kPanelPosition);
        if (ImGui::BeginMenu(tr("desktop.shell.position").c_str()))
        {
            for (std::size_t i = 0; i < values::kPanelPosition.size(); ++i)
            {
                if (ImGui::MenuItem(tr(kPositionKeys.at(i)).c_str(), nullptr, position == values::kPanelPosition.at(i)))
                    m_settings.set(kPanelPosition, values::kPanelPosition.at(i));
            }
            ImGui::EndMenu();
        }
        const bool across = position == "bottom" || position == "top";
        if (ImGui::BeginMenu(tr("desktop.shell.alignment").c_str(), across))
        {
            const std::string_view alignment = m_settings.get(kPanelAlignment);
            for (std::size_t i = 0; i < values::kPanelAlignment.size(); ++i)
            {
                if (ImGui::MenuItem(tr(kAlignmentKeys.at(i)).c_str(), nullptr,
                                    alignment == values::kPanelAlignment.at(i)))
                    m_settings.set(kPanelAlignment, values::kPanelAlignment.at(i));
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(tr("desktop.shell.maximisePanel").c_str(), nullptr, state.maximised))
            toggleMaximised();
        if (ImGui::MenuItem(tr("desktop.shell.resetSize").c_str()))
        {
            (across ? state.size : state.sideSize) = 0;
            changed = true;
        }
        if (ImGui::MenuItem(tr("desktop.shell.hidePanel").c_str()))
            toggleArea(area);
        break;
    }
    }
    if (changed)
        ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::viewItems(const std::string& id)
{
    const std::optional<ShellModel::Place> place = m_model.find(id);
    const Panel* panel = find(id);
    if (!place || !panel)
        return;
    const ShellContainer& container = m_model.area(place->area).containers[place->container];
    const std::string containerId = container.id;
    const bool floating = container.views[place->view].floating;
    // The only open view of the last container of the primary sidebar stays there.
    const bool keeps = !floating && container.openCount() == 1 && !canEmpty(container);
    bool changed = false;
    if (floating ? ImGui::MenuItem(tr("desktop.shell.dock").c_str())
                 : ImGui::MenuItem(tr("desktop.shell.float").c_str(), nullptr, false, !keeps))
    {
        if (floating)
            dockView(id);
        else
            floatView(id);
        return;
    }
    if (ImGui::MenuItem(tr("desktop.shell.hideView").c_str(), nullptr, false, panel->canClose() && !keeps))
    {
        m_model.setOpen(id, false);
        changed = true;
    }
    if (ImGui::BeginMenu(tr("desktop.shell.moveTo").c_str()))
    {
        for (const ShellArea area : kShellAreas)
        {
            ImGui::PushID(static_cast<int>(area));
            ImGui::TextDisabled("%s", areaTitle(area).c_str());
            const bool allowed = area == place->area || !keeps;
            for (const ShellContainer& other : m_model.area(area).containers)
            {
                if (other.id == containerId)
                    continue;
                const std::string label = "   " + std::string(containerIcon(other)) + "  " + containerTitle(other) +
                                          "###" + other.id;
                if (ImGui::MenuItem(label.c_str(), nullptr, false, allowed))
                {
                    m_model.moveView(id, other.id, other.views.size());
                    changed = true;
                    break;
                }
            }
            if (!changed && ImGui::MenuItem(("   " + tr("desktop.shell.newContainer") + "###new").c_str(), nullptr,
                                            false, allowed && (area != place->area || container.views.size() > 1)))
            {
                m_model.newContainer(id, area, m_model.area(area).containers.size());
                changed = true;
            }
            ImGui::PopID();
            if (changed)
                break;
        }
        ImGui::EndMenu();
    }
    if (changed)
    {
        entry(id)->focus = true;
        ImGui::MarkIniSettingsDirty();
    }
}

} // namespace b2op::ui
