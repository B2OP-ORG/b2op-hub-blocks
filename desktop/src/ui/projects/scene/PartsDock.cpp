#include "PartsDock.h"

#include "ui/Look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace b2op::ui
{

namespace
{

float rounded(float v, float step)
{
    return std::round(v / step) * step;
}

} // namespace

const ImGuiWindowClass& PartsDock::draw(SceneEditorState& state, const std::string& id, ImVec2 size, const Name& name)
{
    m_dockspace = ImGui::GetID(id.c_str());
    m_class = ImGuiWindowClass();
    m_class.ClassId = m_dockspace;
    m_class.DockingAllowUnclassed = false;
    m_class.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoWindowMenuButton | ImGuiDockNodeFlags_NoCloseButton;
    if (!ImGui::DockBuilderGetNode(m_dockspace) || m_built != state.layoutVersion())
        build(state, size, name);
    ImGui::DockSpace(m_dockspace, size, ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_NoDockingOverCentralNode, &m_class);
    return m_class;
}

const ImGuiDockNode* PartsDock::central() const
{
    return m_dockspace ? ImGui::DockBuilderGetCentralNode(m_dockspace) : nullptr;
}

void PartsDock::build(SceneEditorState& state, ImVec2 size, const Name& name)
{
    const SceneEditorState::Layout& layout = state.layout();
    ImGui::DockBuilderRemoveNode(m_dockspace);
    ImGui::DockBuilderAddNode(m_dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(m_dockspace, size);
    ImGuiID centre = m_dockspace;
    float room = size.x;
    const auto column = [&](const SceneEditorState::Column& c, ImGuiDir side) {
        std::vector<std::vector<std::string>> groups;
        std::vector<float> shares;
        for (std::size_t i = 0; i < c.groups.size(); ++i)
        {
            std::vector<std::string> open;
            for (const std::string& part : c.groups[i])
                if (!layout.closed.contains(part))
                    open.push_back(part);
            if (!open.empty())
            {
                groups.push_back(std::move(open));
                shares.push_back(i < c.shares.size() ? c.shares[i] : 1.0f);
            }
        }
        if (groups.empty())
            return;
        const float ratio = std::clamp(px(c.width) / std::max(room, 1.0f), 0.1f, 0.45f);
        ImGuiID node = ImGui::DockBuilderSplitNode(centre, side, ratio, nullptr, &centre);
        room *= 1 - ratio;
        float rest = 0;
        for (const float s : shares)
            rest += s;
        for (std::size_t i = 0; i < groups.size(); ++i)
        {
            ImGuiID here = node;
            if (i + 1 < groups.size())
            {
                here = ImGui::DockBuilderSplitNode(node, ImGuiDir_Up, std::clamp(shares[i] / std::max(rest, 0.01f), 0.05f, 0.95f), nullptr, &node);
                rest -= shares[i];
            }
            for (const std::string& part : groups[i])
                ImGui::DockBuilderDockWindow(name(part).c_str(), here);
        }
    };
    column(layout.left, ImGuiDir_Left);
    column(layout.right, ImGuiDir_Right);
    ImGui::DockBuilderFinish(m_dockspace);
    m_built = state.layoutVersion();
    // The arrangement just built is not a change of the user's.
    m_signature.clear();
}

void PartsDock::read(SceneEditorState& state, const Name& name)
{
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
        return;
    const ImGuiDockNode* root = ImGui::DockBuilderGetNode(m_dockspace);
    const ImGuiDockNode* centre = central();
    if (!root || !centre)
        return;
    struct Placed
    {
        std::string part;
        const ImGuiDockNode* node;
    };
    std::vector<Placed> placed;
    std::string signature;
    for (const std::string& part : state.parts())
    {
        if (!state.isOpen(part))
            continue;
        const ImGuiWindow* window = ImGui::FindWindowByName(name(part).c_str());
        if (!window || !window->DockNode || window->DockNode->HostWindow == nullptr)
            continue;
        placed.push_back({part, window->DockNode});
        const ImGuiDockNode* n = window->DockNode;
        signature += part + ":" + std::to_string(n->ID) + ":" + std::to_string(static_cast<int>(n->Pos.x)) + "," + std::to_string(static_cast<int>(n->Pos.y)) +
                     "," + std::to_string(static_cast<int>(n->Size.x)) + "," + std::to_string(static_cast<int>(n->Size.y)) + ";";
    }
    if (placed.empty() || signature == m_signature)
        return;
    const bool first = m_signature.empty();
    m_signature = signature;
    if (first)
        return; // just built

    SceneEditorState::Layout layout;
    layout.closed = state.layout().closed;
    const float scaleBy = std::max(scale(), 0.01f);
    std::map<const ImGuiDockNode*, std::vector<std::string>> byNode;
    for (const Placed& p : placed)
        byNode[p.node].push_back(p.part);
    struct Group
    {
        float y;
        float height;
        std::vector<std::string> parts;
    };
    std::vector<Group> left, right;
    for (auto& [node, partsHere] : byNode)
    {
        // Tabs in the order the node shows them.
        std::vector<std::string> ordered;
        for (const ImGuiWindow* w : node->Windows)
            for (const std::string& part : partsHere)
                if (w->Name == name(part))
                    ordered.push_back(part);
        const bool isLeft = node->Pos.x + node->Size.x / 2 < centre->Pos.x;
        (isLeft ? left : right).push_back({node->Pos.y, node->Size.y, std::move(ordered)});
    }
    const auto column = [&](std::vector<Group>& groups, float width) {
        SceneEditorState::Column c;
        c.width = rounded(width / scaleBy, 1);
        std::ranges::sort(groups, {}, &Group::y);
        float total = 0;
        for (const Group& g : groups)
            total += g.height;
        for (Group& g : groups)
        {
            c.groups.push_back(std::move(g.parts));
            c.shares.push_back(rounded(g.height / std::max(total, 1.0f), 0.01f));
        }
        return c;
    };
    layout.left = column(left, centre->Pos.x - root->Pos.x);
    layout.right = column(right, root->Pos.x + root->Size.x - centre->Pos.x - centre->Size.x);
    // Closed parts come back where they were.
    for (const std::string& part : layout.closed)
        for (const auto* old : {&state.layout().left, &state.layout().right})
            for (const auto& group : old->groups)
                if (std::ranges::find(group, part) != group.end())
                {
                    SceneEditorState::Column& c = old == &state.layout().left ? layout.left : layout.right;
                    c.groups.push_back({part});
                    c.shares.push_back(0.3f);
                }
    if (layout.left.groups.empty())
        layout.left.width = state.layout().left.width;
    if (layout.right.groups.empty())
        layout.right.width = state.layout().right.width;
    state.setLayout(std::move(layout));
    m_built = state.layoutVersion();
}

} // namespace b2op::ui
