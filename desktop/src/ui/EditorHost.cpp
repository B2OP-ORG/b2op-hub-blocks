#include "ui/EditorHost.h"

#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Panels.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

std::vector<EditorHost::Editor>::iterator EditorHost::find(std::string_view id)
{
    return std::ranges::find_if(m_editors, [&](const Editor& e) { return e.document->id() == id; });
}

namespace
{

/// Shows the tab of a docked window; focusing the window would do that too.
void showTab(const char* windowName)
{
    const ImGuiWindow* window = ImGui::FindWindowByName(windowName);
    ImGuiTabBar* bar = window && window->DockNode ? window->DockNode->TabBar : nullptr;
    if (!bar)
        return;
    if (ImGuiTabItem* tab = ImGui::TabBarFindTabByID(bar, window->TabId))
        ImGui::TabBarQueueFocus(bar, tab);
}

} // namespace

void EditorHost::open(std::unique_ptr<Document> document, bool takeFocus)
{
    if (find(document->id()) != m_editors.end())
        activate(document->id(), takeFocus);
    else
        m_editors.push_back({.document = std::move(document), .focus = takeFocus, .front = !takeFocus, .used = ++m_clock});
}

void EditorHost::openBeside(std::unique_ptr<Document> document)
{
    const Document* neighbour = active();
    if (!neighbour || has(document->id()))
    {
        open(std::move(document), !neighbour);
        return;
    }
    m_editors.push_back({.document = std::move(document), .focus = false, .front = true, .beside = neighbour->id()});
}

void EditorHost::moveBeside(std::string_view id)
{
    const auto editor = find(id);
    const Document* neighbour = active();
    if (editor == m_editors.end() || !neighbour || neighbour->id() == id)
        return;
    const ImGuiWindow* window = windowOf(id);
    const ImGuiWindow* other = windowOf(neighbour->id());
    if (window && other && window->DockNode && window->DockNode == other->DockNode)
        editor->beside = neighbour->id();
}

ImGuiWindow* EditorHost::windowOf(std::string_view id)
{
    return ImGui::FindWindowByName(("###doc:" + std::string(id)).c_str());
}

void EditorHost::arrange()
{
    for (Editor& editor : m_editors)
    {
        if (editor.beside.empty())
            continue;
        const ImGuiWindow* neighbour = windowOf(std::exchange(editor.beside, {}));
        const ImGuiDockNode* node = neighbour ? neighbour->DockNode : nullptr;
        // Two columns narrower than this help nobody.
        if (!node || !node->IsLeafNode() || node->Size.x < px(480))
            continue;
        constexpr float kShare = 0.42f;
        ImGuiID right = 0;
        ImGuiID left = 0;
        ImGui::DockBuilderSplitNode(node->ID, ImGuiDir_Right, kShare, &right, &left);
        editor.node = right;
    }
}

void EditorHost::remove(std::string_view id, bool focusNext)
{
    if (const auto editor = find(id); editor != m_editors.end())
        m_editors.erase(editor);
    if (const Document* next = active())
        activate(next->id(), focusNext);
}

void EditorHost::discard(std::string_view id)
{
    // When its file is deleted in a panel, that panel keeps the focus.
    const auto editor = find(id);
    remove(id, editor != m_editors.end() && editor->hasFocus);
}

void EditorHost::close(std::string_view id)
{
    const auto editor = find(id);
    if (editor == m_editors.end())
        return;
    if (!editor->document->asksBeforeClosing())
    {
        remove(id, true);
        return;
    }
    m_dialogs.confirm({.title = tr("desktop.editor.closeTitle", {{"name", editor->document->title()}}),
                       .body = tr("desktop.editor.closeBody"),
                       .confirm = tr("desktop.editor.discard"),
                       .danger = true},
                      [this, id = std::string(id)](bool discard) {
                          if (discard)
                              remove(id, true);
                      });
}

std::size_t EditorHost::modifiedCount() const
{
    return static_cast<std::size_t>(
        std::ranges::count_if(m_editors, [](const Editor& e) { return e.document->asksBeforeClosing(); }));
}

bool EditorHost::has(std::string_view id) const
{
    return document(id) != nullptr;
}

Document* EditorHost::document(std::string_view id) const
{
    const auto editor = std::ranges::find_if(m_editors, [&](const Editor& e) { return e.document->id() == id; });
    return editor == m_editors.end() ? nullptr : editor->document.get();
}

std::vector<Document*> EditorHost::documents() const
{
    std::vector<Document*> result;
    for (const Editor& editor : m_editors)
        result.push_back(editor.document.get());
    return result;
}

void EditorHost::requestQuit(std::function<void()> quit)
{
    const std::size_t count = modifiedCount();
    if (count == 0)
    {
        quit();
        return;
    }
    if (m_asking)
        return; // the close button of the window was pressed again
    m_asking = true;
    m_dialogs.confirm({.title = tr("desktop.editor.quitTitle"),
                       .body = tr("desktop.editor.quitBody", {{"count", count}}),
                       .confirm = tr("desktop.editor.discard"),
                       .danger = true},
                      [this, quit = std::move(quit)](bool discard) {
                          m_asking = false;
                          if (discard)
                              quit();
                      });
}

Document* EditorHost::active() const
{
    const auto latest = std::ranges::max_element(m_editors, {}, &Editor::used);
    return latest == m_editors.end() ? nullptr : latest->document.get();
}

void EditorHost::activate(std::string_view id, bool takeFocus)
{
    const auto editor = find(id);
    if (editor == m_editors.end())
        return;
    (takeFocus ? editor->focus : editor->front) = true;
}

void EditorHost::activateNext(int direction)
{
    const Document* current = active();
    if (!current)
        return;
    const auto position = find(current->id()) - m_editors.begin();
    const auto count = static_cast<std::ptrdiff_t>(m_editors.size());
    m_editors[static_cast<std::size_t>((position + direction + count) % count)].focus = true;
}

void EditorHost::draw(unsigned node)
{
    std::string closing;
    for (Editor& editor : m_editors)
    {
        Document& document = *editor.document;
        // It is placed by arrange() before the next frame.
        const bool waits = !editor.beside.empty();
        if (waits && editor.isNew)
            continue;
        if (editor.isNew || editor.node != 0)
            ImGui::SetNextWindowDockID(editor.node != 0 ? editor.node : node, ImGuiCond_Always);
        if (editor.focus)
        {
            ImGui::SetNextWindowFocus();
            editor.used = ++m_clock;
        }
        // A new window gets its place in the first frame and can take the focus after that.
        const bool quiet = editor.front && !editor.focus && !waits;
        editor.focus = editor.focus && editor.isNew;
        const std::string name = std::string(document.icon()) + "  " + document.title() + "###doc:" + document.id();
        if (quiet)
        {
            showTab(name.c_str());
            // One that covers the active document takes its place; beside it, that stays active.
            const Document* before = active();
            const ImGuiWindow* window = windowOf(document.id());
            const ImGuiWindow* covered = before ? windowOf(before->id()) : nullptr;
            const unsigned goesTo = editor.node != 0 ? editor.node : window ? window->DockId : node;
            if (!covered || covered->DockId == goesTo)
                editor.used = ++m_clock;
        }
        editor.node = 0;
        editor.front = waits || (quiet && editor.isNew);
        editor.isNew = false;

        bool open = true;
        useTabCloseButtonsOnly(true);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        const bool visible = ImGui::Begin(name.c_str(), &open,
                                          ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                              (quiet ? ImGuiWindowFlags_NoFocusOnAppearing : 0) |
                                              (document.isModified() ? ImGuiWindowFlags_UnsavedDocument : 0));
        ImGui::PopStyleVar();
        // After Begin() the last item is the window's tab.
        if (document.hasTabMenu() && ImGui::BeginPopupContextItem("##tabmenu"))
        {
            document.drawTabMenu();
            ImGui::EndPopup();
        }
        editor.hasFocus = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
        if (editor.hasFocus)
        {
            m_undo.focus(document.undoScope());
            if (active() != &document)
                editor.used = ++m_clock;
        }
        if (visible)
            document.draw();
        else
            document.hidden();
        ImGui::End();
        if (!open)
            closing = document.id();
    }
    if (!closing.empty())
        close(closing);
}

// ── TextDocument ─────────────────────────────────────────────────────────────────────────

std::string TextDocument::title() const
{
    return tr("desktop.editor.untitled", {{"number", m_number}});
}

const char* TextDocument::icon() const
{
    return icons::kFileText;
}

void TextDocument::draw()
{
    ImGui::PushFont(fonts().code, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(10), px(8)});
    ImGui::PushStyleColor(ImGuiCol_FrameBg, palette().surface);
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
    // ImGui takes Escape as "cancel" and would put back the text from before the click.
    const std::string before = ImGui::IsKeyPressed(ImGuiKey_Escape) ? m_text : std::string();
    ImGui::InputTextMultiline("##text", &m_text, ImGui::GetContentRegionAvail(), ImGuiInputTextFlags_AllowTabInput);
    if (!before.empty())
        m_text = before;
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
}

} // namespace b2op::ui
