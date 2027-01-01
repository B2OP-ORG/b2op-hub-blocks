#include "ui/ShellModel.h"

#include <algorithm>
#include <numeric>
#include <set>

namespace b2op::ui
{

namespace
{

ShellArea parseArea(std::string_view name, bool& ok)
{
    for (const ShellArea area : kShellAreas)
    {
        if (areaName(area) == name)
            return area;
    }
    ok = false;
    return ShellArea::Primary;
}

/// `total` split by `weights`, none below `min` while there is room for that.
std::vector<float> distribute(float total, const std::vector<float>& weights, float min)
{
    std::vector<float> sizes(weights.size(), 0.0f);
    if (weights.empty() || total <= 0)
        return sizes;
    std::vector<bool> fixed(weights.size(), false);
    if (min * static_cast<float>(weights.size()) > total)
        min = total / static_cast<float>(weights.size());
    // Those that would get too little get the minimum, the rest share what is left.
    for (std::size_t round = 0; round <= weights.size(); ++round)
    {
        float left = total;
        float sum = 0;
        for (std::size_t i = 0; i < weights.size(); ++i)
        {
            if (fixed[i])
                left -= min;
            else
                sum += std::max(weights[i], 0.001f);
        }
        bool changed = false;
        for (std::size_t i = 0; i < weights.size(); ++i)
        {
            if (fixed[i])
            {
                sizes[i] = min;
                continue;
            }
            sizes[i] = left * std::max(weights[i], 0.001f) / std::max(sum, 0.001f);
            if (sizes[i] < min)
            {
                fixed[i] = true;
                changed = true;
            }
        }
        if (!changed)
            break;
    }
    return sizes;
}

std::string uniqueId(const ShellModel& model, std::string base)
{
    std::string id = base;
    for (int n = 2; model.findContainer(id); ++n)
        id = base + "." + std::to_string(n);
    return id;
}

} // namespace

std::string_view areaName(ShellArea area)
{
    switch (area)
    {
    case ShellArea::Primary:
        return "primary";
    case ShellArea::Secondary:
        return "secondary";
    case ShellArea::Panel:
        return "panel";
    }
    return "primary";
}

bool ShellContainer::hasOpenView() const
{
    return std::ranges::any_of(views, &ShellView::docked);
}

const ShellView* ShellContainer::firstOpen() const
{
    const auto found = std::ranges::find_if(views, &ShellView::docked);
    return found == views.end() ? nullptr : &*found;
}

std::size_t ShellContainer::openCount() const
{
    return static_cast<std::size_t>(std::ranges::count_if(views, &ShellView::docked));
}

const ShellBox& ShellRects::of(ShellArea area) const
{
    switch (area)
    {
    case ShellArea::Primary:
        return primary;
    case ShellArea::Secondary:
        return secondary;
    case ShellArea::Panel:
        return panel;
    }
    return primary;
}

// ── Defaults and saving ──────────────────────────────────────────────────────────────────

ShellModel ShellModel::defaults(std::span<const KnownView> views)
{
    ShellModel model;
    model.normalise(views);
    for (ShellAreaState& area : model.m_areas)
        area.active = area.containers.empty() ? std::string() : area.containers.front().id;
    return model;
}

void ShellModel::normalise(std::span<const KnownView> views)
{
    std::set<std::string, std::less<>> seen;
    const auto known = [&](std::string_view id) {
        return std::ranges::any_of(views, [&](const KnownView& v) { return v.id == id; });
    };
    for (ShellAreaState& area : m_areas)
    {
        for (ShellContainer& container : area.containers)
        {
            std::erase_if(container.views, [&](const ShellView& v) {
                return !known(v.id) || !seen.insert(v.id).second;
            });
        }
    }
    for (const KnownView& view : views)
    {
        if (seen.contains(view.id))
            continue;
        seen.insert(view.id);
        if (!view.joins.empty())
        {
            if (const std::optional<Place> place = find(view.joins))
            {
                area(place->area).containers[place->container].views.push_back({.id = view.id});
                continue;
            }
        }
        ShellAreaState& to = area(view.area);
        to.containers.push_back({.id = uniqueId(*this, view.id), .views = {{.id = view.id}}});
    }
    for (ShellAreaState& area : m_areas)
    {
        std::erase_if(area.containers, [](const ShellContainer& c) { return c.views.empty() || c.id.empty(); });
        const ShellContainer* active = nullptr;
        for (const ShellContainer& c : area.containers)
        {
            if (c.id == area.active && c.inBar())
                active = &c;
        }
        if (!active)
        {
            const auto first = std::ranges::find_if(area.containers, &ShellContainer::inBar);
            if (first != area.containers.end())
                area.active = first->id;
        }
    }
}

base::Json ShellModel::toJson() const
{
    base::Json areas = base::Json::object();
    for (const ShellArea which : kShellAreas)
    {
        const ShellAreaState& a = area(which);
        base::Json containers = base::Json::array();
        for (const ShellContainer& c : a.containers)
        {
            base::Json list = base::Json::array();
            for (const ShellView& v : c.views)
            {
                base::Json view = {{"id", v.id}, {"open", v.open}, {"collapsed", v.collapsed}, {"weight", v.weight}};
                if (v.floating)
                    view["floating"] = true;
                if (v.floatWidth > 0)
                    view["float"] = {v.floatX, v.floatY, v.floatWidth, v.floatHeight};
                list.push_back(std::move(view));
            }
            containers.push_back({{"id", c.id}, {"hidden", c.hidden}, {"views", std::move(list)}});
        }
        base::Json json = {{"visible", a.visible}, {"size", a.size}, {"active", a.active},
                           {"containers", std::move(containers)}};
        if (which == ShellArea::Panel)
        {
            json["sideSize"] = a.sideSize;
            json["maximised"] = a.maximised;
        }
        areas[std::string(areaName(which))] = std::move(json);
    }
    return {{"areas", std::move(areas)}};
}

std::optional<ShellModel> ShellModel::fromJson(const base::Json& json)
{
    if (!json.is_object() || !json.contains("areas") || !json["areas"].is_object())
        return std::nullopt;
    ShellModel model;
    try
    {
        for (const auto& [name, value] : json["areas"].items())
        {
            bool ok = true;
            const ShellArea which = parseArea(name, ok);
            if (!ok || !value.is_object())
                continue;
            ShellAreaState& a = model.area(which);
            a.visible = value.value("visible", true);
            a.size = std::max(0.0f, value.value("size", 0.0f));
            a.sideSize = std::max(0.0f, value.value("sideSize", 0.0f));
            a.maximised = value.value("maximised", false);
            a.active = value.value("active", std::string());
            if (!value.contains("containers") || !value["containers"].is_array())
                continue;
            for (const base::Json& c : value["containers"])
            {
                if (!c.is_object())
                    continue;
                ShellContainer container{.id = c.value("id", std::string()), .hidden = c.value("hidden", false)};
                if (c.contains("views") && c["views"].is_array())
                {
                    for (const base::Json& v : c["views"])
                    {
                        if (!v.is_object())
                            continue;
                        ShellView view{.id = v.value("id", std::string()),
                                       .open = v.value("open", true),
                                       .collapsed = v.value("collapsed", false),
                                       .weight = std::max(0.01f, v.value("weight", 1.0f)),
                                       .floating = v.value("floating", false)};
                        if (v.contains("float") && v["float"].is_array() && v["float"].size() == 4)
                        {
                            const base::Json& f = v["float"];
                            view.floatX = f[0].get<float>();
                            view.floatY = f[1].get<float>();
                            view.floatWidth = std::max(0.0f, f[2].get<float>());
                            view.floatHeight = std::max(0.0f, f[3].get<float>());
                        }
                        container.views.push_back(std::move(view));
                    }
                }
                if (!container.id.empty() && !model.findContainer(container.id))
                    a.containers.push_back(std::move(container));
            }
        }
    }
    catch (const base::Json::exception&)
    {
        return std::nullopt;
    }
    return model;
}

// ── Finding ──────────────────────────────────────────────────────────────────────────────

std::optional<ShellModel::Place> ShellModel::find(std::string_view view) const
{
    for (const ShellArea which : kShellAreas)
    {
        const std::vector<ShellContainer>& containers = area(which).containers;
        for (std::size_t c = 0; c < containers.size(); ++c)
        {
            for (std::size_t v = 0; v < containers[c].views.size(); ++v)
            {
                if (containers[c].views[v].id == view)
                    return Place{which, c, v};
            }
        }
    }
    return std::nullopt;
}

std::optional<std::pair<ShellArea, std::size_t>> ShellModel::findContainer(std::string_view id) const
{
    for (const ShellArea which : kShellAreas)
    {
        const std::vector<ShellContainer>& containers = area(which).containers;
        for (std::size_t c = 0; c < containers.size(); ++c)
        {
            if (containers[c].id == id)
                return std::pair{which, c};
        }
    }
    return std::nullopt;
}

ShellContainer* ShellModel::container(std::string_view id)
{
    const auto found = findContainer(id);
    return found ? &area(found->first).containers[found->second] : nullptr;
}

const ShellContainer* ShellModel::container(std::string_view id) const
{
    const auto found = findContainer(id);
    return found ? &area(found->first).containers[found->second] : nullptr;
}

const ShellView* ShellModel::view(std::string_view id) const
{
    const std::optional<Place> place = find(id);
    return place ? &area(place->area).containers[place->container].views[place->view] : nullptr;
}

bool ShellModel::isShown(std::string_view id) const
{
    const std::optional<Place> place = find(id);
    if (!place)
        return false;
    const ShellContainer& c = area(place->area).containers[place->container];
    const ShellView& v = c.views[place->view];
    return v.open && (v.floating || !c.hidden);
}

const ShellContainer* ShellModel::activeContainer(ShellArea which) const
{
    const ShellAreaState& a = area(which);
    for (const ShellContainer& c : a.containers)
    {
        if (c.id == a.active && c.inBar())
            return &c;
    }
    return nullptr;
}

bool ShellModel::isAreaShown(ShellArea which) const
{
    return area(which).visible && activeContainer(which);
}

std::vector<const ShellContainer*> ShellModel::barContainers(ShellArea which) const
{
    std::vector<const ShellContainer*> list;
    for (const ShellContainer& c : area(which).containers)
    {
        if (c.inBar())
            list.push_back(&c);
    }
    return list;
}

// ── Changes ──────────────────────────────────────────────────────────────────────────────

void ShellModel::setOpen(std::string_view id, bool open)
{
    const std::optional<Place> place = find(id);
    if (!place)
        return;
    ShellAreaState& a = area(place->area);
    ShellContainer& c = a.containers[place->container];
    c.views[place->view].open = open;
    if (open)
    {
        c.hidden = false;
        return;
    }
    // The active one went out of the bar: the next one takes its place.
    if (a.active == c.id && !c.inBar())
    {
        const auto next = std::ranges::find_if(a.containers, &ShellContainer::inBar);
        if (next != a.containers.end())
            a.active = next->id;
    }
}

void ShellModel::reveal(std::string_view id)
{
    const std::optional<Place> place = find(id);
    if (!place)
        return;
    ShellAreaState& a = area(place->area);
    ShellContainer& c = a.containers[place->container];
    c.views[place->view].open = true;
    if (c.views[place->view].floating)
        return;
    c.views[place->view].collapsed = false;
    c.hidden = false;
    a.active = c.id;
    a.visible = true;
}

void ShellModel::activate(std::string_view id)
{
    const auto found = findContainer(id);
    if (!found)
        return;
    ShellAreaState& a = area(found->first);
    a.active = std::string(id);
    a.visible = true;
}

void ShellModel::clickContainer(std::string_view id)
{
    const auto found = findContainer(id);
    if (!found)
        return;
    ShellAreaState& a = area(found->first);
    if (a.active == id && a.visible)
        a.visible = false;
    else
        activate(id);
}

bool ShellModel::hideContainer(std::string_view id)
{
    const auto found = findContainer(id);
    if (!found)
        return false;
    ShellContainer& c = area(found->first).containers[found->second];
    if (found->first == ShellArea::Primary && c.inBar() && barContainers(ShellArea::Primary).size() <= 1)
        return false;
    c.hidden = true;
    ShellAreaState& a = area(found->first);
    if (a.active == id)
    {
        const auto next = std::ranges::find_if(a.containers, &ShellContainer::inBar);
        if (next != a.containers.end())
            a.active = next->id;
    }
    return true;
}

void ShellModel::showContainer(std::string_view id)
{
    ShellContainer* c = container(id);
    if (!c)
        return;
    c->hidden = false;
    if (!c->hasOpenView())
    {
        for (ShellView& v : c->views)
            v.open = true;
    }
    activate(id);
}

void ShellModel::moveContainer(std::string_view id, ShellArea to, std::size_t index)
{
    const auto found = findContainer(id);
    if (!found)
        return;
    ShellAreaState& from = area(found->first);
    ShellContainer moving = std::move(from.containers[found->second]);
    from.containers.erase(from.containers.begin() + static_cast<std::ptrdiff_t>(found->second));
    if (found->first == to && index > found->second)
        --index;
    if (from.active == id)
    {
        const auto next = std::ranges::find_if(from.containers, &ShellContainer::inBar);
        from.active = next == from.containers.end() ? std::string() : next->id;
    }
    ShellAreaState& target = area(to);
    index = std::min(index, target.containers.size());
    target.containers.insert(target.containers.begin() + static_cast<std::ptrdiff_t>(index), std::move(moving));
    target.active = std::string(id);
    target.visible = true;
}

void ShellModel::moveContainerBy(std::string_view id, int direction)
{
    const auto found = findContainer(id);
    if (!found || direction == 0)
        return;
    std::vector<ShellContainer>& list = area(found->first).containers;
    // The next neighbour in the bar; hidden ones in between keep their places.
    std::ptrdiff_t other = static_cast<std::ptrdiff_t>(found->second);
    do
        other += direction;
    while (other >= 0 && other < static_cast<std::ptrdiff_t>(list.size()) &&
           !list[static_cast<std::size_t>(other)].inBar());
    if (other < 0 || other >= static_cast<std::ptrdiff_t>(list.size()))
        return;
    std::swap(list[found->second], list[static_cast<std::size_t>(other)]);
}

void ShellModel::moveView(std::string_view id, std::string_view containerId, std::size_t index)
{
    const std::optional<Place> place = find(id);
    if (!place || !container(containerId))
        return;
    ShellContainer& source = area(place->area).containers[place->container];
    const std::string sourceId = source.id;
    ShellView moving = std::move(source.views[place->view]);
    source.views.erase(source.views.begin() + static_cast<std::ptrdiff_t>(place->view));
    if (sourceId == containerId && index > place->view)
        --index;
    moving.open = true;
    moving.collapsed = false;
    moving.floating = false;
    ShellContainer& target = *container(containerId);
    index = std::min(index, target.views.size());
    target.views.insert(target.views.begin() + static_cast<std::ptrdiff_t>(index), std::move(moving));
    target.hidden = false;
    const auto targetPlace = findContainer(containerId);
    activate(containerId);
    // A container left without views goes away.
    if (sourceId != containerId)
    {
        ShellAreaState& a = area(place->area);
        std::erase_if(a.containers, [&](const ShellContainer& c) { return c.id == sourceId && c.views.empty(); });
        if (a.active == sourceId && !container(sourceId))
        {
            const auto next = std::ranges::find_if(a.containers, &ShellContainer::inBar);
            a.active = next == a.containers.end() ? std::string() : next->id;
        }
        if (targetPlace)
            area(targetPlace->first).active = std::string(containerId);
    }
}

void ShellModel::mergeContainer(std::string_view id, std::string_view target, std::size_t index)
{
    const ShellContainer* source = container(id);
    if (!source || id == target || !container(target))
        return;
    std::vector<std::string> views;
    for (const ShellView& v : source->views)
        views.push_back(v.id);
    // Each view before the next one's place keeps their order.
    const std::string into(target);
    for (const std::string& view : views)
    {
        moveView(view, into, index);
        ++index;
    }
}

std::string ShellModel::newContainer(std::string_view id, ShellArea to, std::size_t index)
{
    const std::optional<Place> place = find(id);
    if (!place)
        return {};
    const std::string containerId = uniqueId(*this, "c." + std::string(id));
    ShellAreaState& target = area(to);
    index = std::min(index, target.containers.size());
    target.containers.insert(target.containers.begin() + static_cast<std::ptrdiff_t>(index), {.id = containerId});
    moveView(id, containerId, 0);
    return containerId;
}

void ShellModel::floatView(std::string_view id, const ShellBox& box)
{
    const std::optional<Place> place = find(id);
    if (!place)
        return;
    ShellAreaState& a = area(place->area);
    ShellContainer& c = a.containers[place->container];
    ShellView& v = c.views[place->view];
    v.open = true;
    v.floating = true;
    v.floatX = box.x0;
    v.floatY = box.y0;
    v.floatWidth = box.width();
    v.floatHeight = box.height();
    if (a.active == c.id && !c.inBar())
    {
        const auto next = std::ranges::find_if(a.containers, &ShellContainer::inBar);
        if (next != a.containers.end())
            a.active = next->id;
    }
}

void ShellModel::dockView(std::string_view id)
{
    const std::optional<Place> place = find(id);
    if (!place)
        return;
    area(place->area).containers[place->container].views[place->view].floating = false;
    reveal(id);
}

std::vector<const ShellView*> ShellModel::floatingViews() const
{
    std::vector<const ShellView*> list;
    for (const ShellAreaState& a : m_areas)
    {
        for (const ShellContainer& c : a.containers)
        {
            for (const ShellView& v : c.views)
            {
                if (v.open && v.floating)
                    list.push_back(&v);
            }
        }
    }
    return list;
}

void ShellModel::setFloatBox(std::string_view id, const ShellBox& box)
{
    const std::optional<Place> place = find(id);
    if (!place)
        return;
    ShellView& v = area(place->area).containers[place->container].views[place->view];
    v.floatX = box.x0;
    v.floatY = box.y0;
    v.floatWidth = box.width();
    v.floatHeight = box.height();
}

void ShellModel::toggleCollapsed(std::string_view id)
{
    const std::optional<Place> place = find(id);
    if (!place)
        return;
    bool& collapsed = area(place->area).containers[place->container].views[place->view].collapsed;
    collapsed = !collapsed;
}

// ── Sizes ────────────────────────────────────────────────────────────────────────────────

ShellRects ShellModel::rects(const ShellBox& work, const ShellMetrics& m) const
{
    ShellRects r;
    ShellBox rest = work;
    if (m.primaryLeft)
    {
        r.activity = {work.x0, work.y0, std::min(work.x1, work.x0 + m.activityBar), work.y1};
        rest.x0 = r.activity.x1;
    }
    else
    {
        r.activity = {std::max(work.x0, work.x1 - m.activityBar), work.y0, work.x1, work.y1};
        rest.x1 = r.activity.x0;
    }
    const float width = std::max(0.0f, rest.width());
    const float height = std::max(0.0f, rest.height());
    const auto stored = [&](float size, float fallback) { return size > 0 ? size * m.scale : fallback; };
    const auto clampTo = [](float value, float low, float high) { return std::clamp(value, low, std::max(low, high)); };

    const bool showPrimary = isAreaShown(ShellArea::Primary);
    const bool showSecondary = isAreaShown(ShellArea::Secondary);
    const bool showPanel = isAreaShown(ShellArea::Panel);
    const float maxSidebar = width * 0.45f;
    float primary = showPrimary ? clampTo(stored(area(ShellArea::Primary).size, m.defaultSidebar), m.minSidebar, maxSidebar) : 0;
    float secondary =
        showSecondary ? clampTo(stored(area(ShellArea::Secondary).size, m.defaultSidebar), m.minSidebar, maxSidebar) : 0;
    // Both together leave room for the editors, while they can.
    if (const float over = primary + secondary - (width - m.minEditors); over > 0 && primary + secondary > 0)
    {
        const float share = primary / (primary + secondary);
        primary = std::max(std::min(primary, m.minSidebar), primary - over * share);
        secondary = std::max(std::min(secondary, m.minSidebar), secondary - over * (1 - share));
    }
    const float left = m.primaryLeft ? primary : secondary;
    const float right = m.primaryLeft ? secondary : primary;
    ShellBox leftBox{rest.x0, rest.y0, rest.x0 + left, rest.y1};
    ShellBox rightBox{rest.x1 - right, rest.y0, rest.x1, rest.y1};
    const ShellAreaState& panel = area(ShellArea::Panel);

    if (m.position == PanelPosition::Left || m.position == PanelPosition::Right)
    {
        const float available = std::max(0.0f, width - left - right);
        float size = 0;
        if (showPanel)
            size = panel.maximised ? available
                                   : std::min(available, clampTo(stored(panel.sideSize, m.defaultPanelSide), m.minPanel,
                                                                 available - m.minEditors));
        if (m.position == PanelPosition::Left)
        {
            r.panel = {leftBox.x1, rest.y0, leftBox.x1 + size, rest.y1};
            r.editors = {r.panel.x1, rest.y0, rightBox.x0, rest.y1};
        }
        else
        {
            r.panel = {rightBox.x0 - size, rest.y0, rightBox.x0, rest.y1};
            r.editors = {leftBox.x1, rest.y0, r.panel.x0, rest.y1};
        }
    }
    else
    {
        float size = 0;
        if (showPanel)
            size = panel.maximised ? height
                                   : std::min(height, clampTo(stored(panel.size, m.defaultPanel), m.minPanel,
                                                              height - m.minEditors));
        // A maximised panel leaves the sidebars as they are.
        const PanelAlignment alignment = panel.maximised ? PanelAlignment::Center : m.alignment;
        const bool underLeft = alignment == PanelAlignment::Justify || alignment == PanelAlignment::Left;
        const bool underRight = alignment == PanelAlignment::Justify || alignment == PanelAlignment::Right;
        const bool bottom = m.position == PanelPosition::Bottom;
        const float panelY0 = bottom ? rest.y1 - size : rest.y0;
        const float panelY1 = bottom ? rest.y1 : rest.y0 + size;
        const float x0 = underLeft ? rest.x0 : leftBox.x1;
        const float x1 = underRight ? rest.x1 : rightBox.x0;
        r.panel = {x0, panelY0, x1, panelY1};
        const auto shorten = [&](ShellBox& box) {
            if (bottom)
                box.y1 = panelY0;
            else
                box.y0 = panelY1;
        };
        if (showPanel && underLeft)
            shorten(leftBox);
        if (showPanel && underRight)
            shorten(rightBox);
        r.editors = {leftBox.x1, bottom ? rest.y0 : panelY1, rightBox.x0, bottom ? panelY0 : rest.y1};
    }
    if (!showPanel)
        r.panel = {};
    ShellBox& primaryBox = m.primaryLeft ? leftBox : rightBox;
    ShellBox& secondaryBox = m.primaryLeft ? rightBox : leftBox;
    r.primary = showPrimary ? primaryBox : ShellBox{};
    r.secondary = showSecondary ? secondaryBox : ShellBox{};
    return r;
}

std::vector<ShellSection> ShellModel::sections(const ShellContainer& container, const ShellBox& box, float header,
                                               float minBody, bool horizontal)
{
    std::vector<ShellSection> list;
    std::vector<const ShellView*> open;
    for (const ShellView& v : container.views)
    {
        if (v.docked())
            open.push_back(&v);
    }
    if (open.empty())
        return list;
    if (open.size() == 1)
    {
        list.push_back({.view = open.front()->id, .body = box});
        return list;
    }
    if (horizontal)
    {
        std::vector<float> weights;
        for (const ShellView* v : open)
            weights.push_back(v->weight);
        const std::vector<float> widths = distribute(box.width(), weights, minBody);
        float x = box.x0;
        for (std::size_t i = 0; i < open.size(); ++i)
        {
            const float x1 = i + 1 == open.size() ? box.x1 : x + widths[i];
            const float headerEnd = std::min(box.y1, box.y0 + header);
            list.push_back({.view = open[i]->id, .header = {x, box.y0, x1, headerEnd}, .body = {x, headerEnd, x1, box.y1}});
            x = x1;
        }
        return list;
    }
    std::vector<float> weights;
    for (const ShellView* v : open)
    {
        if (!v->collapsed)
            weights.push_back(v->weight);
    }
    const float bodies = std::max(0.0f, box.height() - header * static_cast<float>(open.size()));
    const std::vector<float> heights = distribute(bodies, weights, minBody);
    float y = box.y0;
    std::size_t expanded = 0;
    for (const ShellView* v : open)
    {
        const float headerEnd = std::min(box.y1, y + header);
        ShellSection section{.view = v->id, .header = {box.x0, y, box.x1, headerEnd}};
        y = headerEnd;
        if (!v->collapsed)
        {
            const float end = std::min(box.y1, y + heights[expanded++]);
            section.body = {box.x0, y, box.x1, end};
            y = end;
        }
        list.push_back(std::move(section));
    }
    return list;
}

void ShellModel::resizeSections(ShellContainer& container, std::span<const ShellSection> sections, std::size_t index,
                                float delta, float minBody, bool horizontal)
{
    const auto length = [&](const ShellSection& s) { return horizontal ? s.body.width() : s.body.height(); };
    const auto expanded = [&](const ShellSection& s) { return !s.body.empty(); };
    if (index >= sections.size() || !expanded(sections[index]))
        return;
    std::size_t next = index + 1;
    while (next < sections.size() && !expanded(sections[next]))
        ++next;
    if (next >= sections.size())
        return;
    const float a = length(sections[index]);
    const float b = length(sections[next]);
    const float low = std::min(minBody, (a + b) / 2);
    const float newA = std::clamp(a + delta, low, a + b - low);
    for (const ShellSection& s : sections)
    {
        if (!expanded(s))
            continue;
        float size = length(s);
        if (&s == &sections[index])
            size = newA;
        else if (&s == &sections[next])
            size = a + b - newA;
        for (ShellView& v : container.views)
        {
            if (v.id == s.view)
                v.weight = std::max(size, 1.0f);
        }
    }
}

} // namespace b2op::ui
