#include "DocsUi.h"

#include "base/Files.h"
#include "base/Strings.h"
#include "docs/Pages.h"
#include "docs/Pictures.h"
#include "i18n/Translations.h"
#include "settings/Schema.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

namespace
{

constexpr std::string_view kPageScheme = "doc:";

/// A text shown with richText(), as it is.
std::string escaped(std::string_view text)
{
    std::string out;
    for (const char c : text)
    {
        if (c == '<')
            out += "&lt;";
        else if (c == '>')
            out += "&gt;";
        else if (c == '&')
            out += "&amp;";
        else
            out += c;
    }
    return out;
}

} // namespace

// ── DocsUi ───────────────────────────────────────────────────────────────────────────────

DocsUi::DocsUi(Needs needs) : m_needs(std::move(needs)), m_blocks(docs::pictureSources(m_needs.library.resources())) {}

std::shared_ptr<BlockPicture> DocsUi::blockPicture(const std::string& name)
{
    return m_blocks.find(name, i18n::translations().language());
}

float DocsUi::zoom() const
{
    return static_cast<float>(m_needs.settings.get(settings::kDocsZoom));
}

void DocsUi::zoomBy(int steps)
{
    // Always whole steps: many small additions would leave them.
    const double now = std::round(m_needs.settings.get(settings::kDocsZoom) / settings::kDocsZoom.step);
    m_needs.settings.set(settings::kDocsZoom, (now + steps) * settings::kDocsZoom.step);
}

void DocsUi::resetZoom()
{
    m_needs.settings.reset(settings::kDocsZoom.path);
}

const docs::Content* DocsUi::content()
{
    m_needs.library.want(i18n::translations().language());
    return m_needs.library.content();
}

std::optional<docs::PictureFile> DocsUi::picture(const std::string& name, bool dark) const
{
    return docs::findPicture(m_needs.library.resources(), name, i18n::translations().language(), dark);
}

void DocsUi::drawMissing()
{
    if (const std::optional<base::Error>& error = m_needs.library.error())
        warningBox(tr("desktop.docs.damaged", {{"error", tr(*error)}}));
    else
        emptyNote(tr("desktop.docs.loading"), icons::kLoaderCircle);
}

void DocsUi::open(const std::string& page, bool newTab, bool takeFocus)
{
    auto* last = dynamic_cast<DocDocument*>(m_needs.editors.document(m_lastTab));
    if (last && !newTab)
    {
        last->go(page);
        m_needs.editors.activate(m_lastTab, takeFocus);
        return;
    }
    auto document = std::make_unique<DocDocument>(*this, m_nextTab++, page);
    m_lastTab = document->id();
    m_needs.editors.open(std::move(document), takeFocus);
}

void DocsUi::help(const std::string& page)
{
    if (auto* last = dynamic_cast<DocDocument*>(m_needs.editors.document(m_lastTab)))
    {
        last->go(page);
        if (std::exchange(m_besideTab, m_lastTab) != m_lastTab)
            m_needs.editors.moveBeside(m_lastTab);
        m_needs.editors.activate(m_lastTab, false);
        return;
    }
    auto document = std::make_unique<DocDocument>(*this, m_nextTab++, page);
    m_lastTab = document->id();
    m_besideTab = m_lastTab;
    m_needs.editors.openBeside(std::move(document));
}

void DocsUi::search(const std::string& query)
{
    m_search = query;
    m_needs.showPanel();
}

void DocsUi::whenRead(std::function<void(const docs::Content& content)> then)
{
    if (const docs::Content* now = content())
        then(*now);
    else
        m_later = std::move(then);
}

void DocsUi::update()
{
    if (!m_later)
        return;
    if (const docs::Content* now = content())
        std::exchange(m_later, {})(*now);
    else if (m_needs.library.error())
    {
        // The panel says what is wrong.
        m_later = {};
        m_needs.showPanel();
    }
}

std::string DocsUi::pageOf(const std::string& name, const std::vector<lsp::Location>& definitions)
{
    const docs::Content* now = content();
    if (!now)
        return {};
    const docs::Reference& reference = *now->reference;
    for (const lsp::Location& place : definitions)
    {
        std::string file = base::pathToUtf8(place.file);
        std::ranges::replace(file, '\\', '/');
        // The project's own files are not read here: only those with the name of a package.
        if (!reference.definedAt(file, "\n", 0, 0))
            continue;
        const base::Result<std::string> source = base::readFile(place.file);
        const std::optional<docs::Target> target =
            source ? reference.definedAt(file, *source, place.range.start.line, place.range.start.column) : std::nullopt;
        if (target)
            return target->id();
    }
    const std::optional<docs::Target> target = reference.resolveQualified(name);
    return target ? target->id() : std::string();
}

void DocsUi::helpForName(const std::string& name, const std::vector<lsp::Location>& definitions)
{
    whenRead([this, name, definitions](const docs::Content&) {
        if (const std::string page = pageOf(name, definitions); !page.empty())
            help(page);
        else
            search(name.substr(name.rfind('.') + 1));
    });
}

std::string DocsUi::blockPage(const std::string& type)
{
    const docs::Content* now = content();
    return now ? docs::HelpTable::find(now->help.blocks, type) : std::string();
}

void DocsUi::helpFor(docs::HelpTable::Pages docs::HelpTable::* table, const std::string& key, const std::string& otherwise)
{
    whenRead([this, table, key, otherwise](const docs::Content& now) {
        const std::string page = docs::HelpTable::find(now.help.*table, key);
        help(page.empty() ? otherwise : page);
    });
}

bool DocsUi::openOutside(const std::string& address)
{
    if (address.starts_with(kPageScheme))
        return false;
    if (!isSafeAddress(address))
    {
        m_needs.dialogs.message(tr("desktop.docs.linkRefusedTitle"), tr("desktop.docs.linkRefused"));
        return true;
    }
    m_needs.dialogs.confirm({.title = tr("desktop.docs.linkTitle"), .body = escaped(address), .confirm = tr("common.open")},
                            [this, address](bool yes) {
                                if (yes)
                                    m_needs.openUrl(address);
                            });
    return true;
}

void DocsUi::follow(const std::string& address)
{
    if (!openOutside(address))
        help(address.substr(kPageScheme.size()));
}

std::string DocsUi::currentPage() const
{
    const auto* last = dynamic_cast<const DocDocument*>(m_needs.editors.document(m_lastTab));
    return last ? last->page() : std::string();
}

// ── DocDocument ──────────────────────────────────────────────────────────────────────────

DocDocument::DocDocument(DocsUi& ui, int number, std::string page) : m_ui(ui), m_number(number), m_history{{std::move(page), std::nullopt}}, m_snippets(ui.language(), m_view)
{
    m_view.setBlockPictures([this](const std::string& name) { return m_ui.blockPicture(name); });
    m_view.setPictures([this](const std::string& name, bool dark) { return m_ui.picture(name, dark); });
    update();
}

std::string DocDocument::title() const
{
    return m_title.empty() ? tr("sidebar.tabs.docs") : m_title;
}

const char* DocDocument::icon() const
{
    return icons::kBookOpen;
}

void DocDocument::go(const std::string& page)
{
    if (m_shown == m_at)
        m_history[m_at].position = m_view.position();
    if (page == m_history[m_at].page)
    {
        // Again to its anchor, or to the top.
        m_history[m_at].position.reset();
        m_shown.reset();
        update();
        return;
    }
    m_history.resize(m_at + 1);
    m_history.push_back({page, std::nullopt});
    ++m_at;
    update();
}

bool DocDocument::canStep(int direction) const
{
    return direction < 0 ? m_at > 0 : m_at + 1 < m_history.size();
}

void DocDocument::step(int direction)
{
    if (!canStep(direction))
        return;
    if (m_shown == m_at)
        m_history[m_at].position = m_view.position();
    m_at += static_cast<std::size_t>(static_cast<std::ptrdiff_t>(direction));
    update();
}

void DocDocument::update()
{
    const docs::Content* content = m_ui.content();
    if (!content || (m_shown == m_at && m_revision == m_ui.revision()))
        return;
    m_shown = m_at;
    m_revision = m_ui.revision();
    const Visit& visit = m_history[m_at];
    const std::optional<docs::Page> page = content->page(visit.page);
    m_missing = !page;
    m_title = page ? page->title : std::string();
    m_view.show(page ? docs::parseMarkdown(page->markdown) : docs::Document(), page && !visit.position ? page->anchor : std::string(),
                visit.position.value_or(0));
    m_snippets.show(m_view.document());
}

bool DocDocument::help()
{
    if (const std::optional<docs::Range> name = m_view.currentName())
        helpOn(*name);
    else
        m_ui.showPanel();
    return true;
}

void DocDocument::helpOn(docs::Range name)
{
    m_snippets.find(name, [this](const std::string& full, const std::vector<lsp::Location>& definitions) {
        // Here and not in another tab: the way back is one key.
        if (const std::string page = m_ui.pageOf(full, definitions); !page.empty())
            go(page);
        else
            m_ui.search(full.substr(full.rfind('.') + 1));
    });
}

void DocDocument::handleZoom()
{
    // These win over the commands that zoom the whole window while a page has the focus.
    const auto pressed = [](ImGuiKey key) { return ImGui::Shortcut(ImGuiMod_Ctrl | key, ImGuiInputFlags_Repeat); };
    if (pressed(ImGuiKey_Equal) || pressed(ImGuiKey_KeypadAdd))
        m_ui.zoomBy(1);
    if (pressed(ImGuiKey_Minus) || pressed(ImGuiKey_KeypadSubtract))
        m_ui.zoomBy(-1);
    if (pressed(ImGuiKey_0) || pressed(ImGuiKey_Keypad0))
        m_ui.resetZoom();
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.KeyCtrl || !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
    {
        m_wheel = 0;
        return;
    }
    m_wheel += io.MouseWheel;
    if (const float steps = std::trunc(m_wheel); steps != 0)
    {
        m_wheel -= steps;
        m_ui.zoomBy(static_cast<int>(steps));
    }
}

void DocDocument::drawToolbar()
{
    const float percentWidth = px(48);
    toolbarRight(2 * iconButtonWidth() + percentWidth + 2 * ImGui::GetStyle().ItemSpacing.x);
    const double zoom = m_ui.zoom();
    if (iconButton("zoomOut", icons::kZoomOut, tr("components.zoom.out"), {.enabled = zoom > settings::kDocsZoom.min + 0.01}))
        m_ui.zoomBy(-1);
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, px(3)});
    if (ImGui::Button((std::to_string(std::lround(zoom * 100)) + "%###zoomReset").c_str(), {percentWidth, px(24)}))
        m_ui.resetZoom();
    ImGui::PopStyleVar(2);
    tooltip(tr("components.zoom.reset"));
    ImGui::SameLine();
    if (iconButton("zoomIn", icons::kZoomIn, tr("components.zoom.in"), {.enabled = zoom < settings::kDocsZoom.max - 0.01}))
        m_ui.zoomBy(1);
}

void DocDocument::draw()
{
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    if (focused)
        m_ui.used(id());
    handleZoom();
    beginToolbar("tools");
    int direction = 0;
    if (iconButton("back", icons::kArrowLeft, tr("docs.back"), {.enabled = canStep(-1)}))
        direction = -1;
    if (iconButton("forward", icons::kArrowRight, tr("desktop.docs.forward"), {.enabled = canStep(1)}))
        direction = 1;
    drawToolbar();
    endToolbar();
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    if ((focused && ImGui::IsKeyChordPressed(ImGuiMod_Alt | ImGuiKey_LeftArrow)) || (hovered && ImGui::IsMouseClicked(3)))
        direction = -1;
    if ((focused && ImGui::IsKeyChordPressed(ImGuiMod_Alt | ImGuiKey_RightArrow)) || (hovered && ImGui::IsMouseClicked(4)))
        direction = 1;
    if (direction != 0)
        step(direction);
    update();
    if (m_shown != m_at)
    {
        m_ui.drawMissing();
        return;
    }
    if (m_missing)
    {
        emptyNote(tr("docs.missingPage"), icons::kInfo);
        return;
    }
    m_view.setZoom(m_ui.zoom());
    DocView::Events events = m_view.draw();
    if (const DocView::Events inHelp = m_snippets.update(); !inHelp.link.empty())
    {
        events.link = inHelp.link;
        events.newTab = inHelp.newTab;
    }
    if (events.definition)
        m_snippets.goToDefinition(*events.definition);
    if (events.help)
        helpOn(*events.help);
    if (events.openCode)
        m_ui.openCode(*events.openCode);
    if (!events.link.empty() && !m_ui.openOutside(events.link))
    {
        const std::string page = events.link.substr(kPageScheme.size());
        if (events.newTab)
            m_ui.open(page, true);
        else
            go(page);
    }
}

// ── DocsPanel ────────────────────────────────────────────────────────────────────────────

std::string DocsPanel::title() const
{
    return tr("sidebar.tabs.docs");
}

const char* DocsPanel::icon() const
{
    return icons::kBookOpen;
}

void DocsPanel::addModule(std::vector<TreeView::Row>& rows, const docs::Module& module, const docs::Reference& reference, int depth) const
{
    const std::vector<const docs::Member*> classes = docs::classesOf(module);
    const std::string id = docs::Target{module.name, ""}.id();
    const bool open = m_toggled.contains(id);
    rows.push_back({.id = id,
                    .label = module.title,
                    .icon = icons::kPackage,
                    .depth = depth,
                    .folder = !module.children.empty() || !classes.empty(),
                    .open = open,
                    .draggable = false,
                    .renamable = false,
                    .tooltip = module.name});
    if (!open)
        return;
    for (const std::string& child : module.children)
        addModule(rows, *reference.module(child), reference, depth + 1);
    for (const docs::Member* cls : classes)
        rows.push_back({.id = docs::Target{module.name, cls->name}.id(),
                        .label = docs::shownName(cls->name),
                        .icon = icons::kBox,
                        .depth = depth + 1,
                        .draggable = false,
                        .renamable = false,
                        .tooltip = module.name + "." + docs::shownName(cls->name)});
}

void DocsPanel::drawResults(const docs::Content& content)
{
    if (m_foundQuery != m_query || m_foundRevision != m_ui.revision())
    {
        m_results = content.search.find(m_query);
        m_foundQuery = m_query;
        m_foundRevision = m_ui.revision();
    }
    if (m_results.empty())
    {
        emptyNote(tr("docs.nothingFound", {{"query", m_query}}), icons::kSearch);
        return;
    }
    ImGui::BeginChild("results", {0, 0}, ImGuiChildFlags_NavFlattened);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    const std::string current = m_ui.currentPage();
    for (const docs::SearchResult& result : m_results)
    {
        const RowEvents events = listRow(result.page.c_str(), result.label,
                                         {.icon = result.isGuide ? icons::kFileText : icons::kBox,
                                          .detail = result.guide.empty() ? result.detail : result.guide + ": " + result.detail,
                                          .selected = result.page == current});
        if (events.clicked)
            m_ui.open(result.page, ImGui::GetIO().KeyCtrl, false);
        if (events.menu)
        {
            m_menuPage = result.page;
            m_openMenu = true;
        }
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void DocsPanel::draw()
{
    const docs::Content* content = m_ui.content();
    if (!content)
    {
        m_ui.drawMissing();
        return;
    }
    if (std::optional<std::string> wanted = m_ui.takeSearch())
        m_query = std::move(*wanted);
    // Enter ends the text field, which had the keyboard in the frame before.
    const bool typing = ImGui::IsWindowFocused() && ImGui::GetIO().WantTextInput;
    ImGui::SetNextItemWidth(-1);
    searchField("search", m_query, tr("docs.searchPlaceholder"));
    ImGui::Dummy({0, px(2)});
    if (!base::trim(m_query).empty())
    {
        drawResults(*content);
        if (typing && !m_results.empty() && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)))
            m_ui.open(m_results.front().page, false, false);
        drawMenu();
        return;
    }
    const auto group = [&](const std::string& id, const std::string& label) {
        const bool open = !m_toggled.contains(id);
        TreeView::Row row{.id = id, .folder = true, .open = open, .draggable = false, .renamable = false};
        row.parts = {{label, TreeView::Part::Look::Dim}};
        return row;
    };
    std::vector<TreeView::Row> rows;
    std::string last;
    for (const docs::Guide& guide : content->guides)
    {
        const std::string id = "group:" + guide.group;
        if (std::exchange(last, id) != id)
            rows.push_back(group(id, tr("docs.guideGroups." + guide.group)));
        if (!m_toggled.contains(id))
            rows.push_back({.id = "guide:" + guide.id,
                            .label = guide.title,
                            .icon = icons::kFileText,
                            .depth = 1,
                            .draggable = false,
                            .renamable = false});
    }
    rows.push_back(group("group:reference", tr("docs.reference")));
    if (rows.back().open)
    {
        for (const std::string& root : content->reference->roots())
            addModule(rows, *content->reference->module(root), *content->reference, 1);
    }

    // The page that is shown is marked, also when a link led to it.
    if (std::string page = m_ui.currentPage(); page != m_page)
    {
        m_page = std::move(page);
        // An entry without a row of its own: its module.
        const bool hasRow = std::ranges::contains(rows, m_page, &TreeView::Row::id);
        m_tree.select(hasRow ? m_page : m_page.substr(0, m_page.find('#')));
    }
    ImGui::BeginChild("tree", {0, 0}, ImGuiChildFlags_NavFlattened);
    const TreeView::Events events = m_tree.draw("docs", rows);
    const bool isPage = !events.selected.empty() && !events.selected.starts_with("group:");
    // A click on a module's name shows its page and opens it, but does not close it.
    if (!events.toggled.empty() && (!isPage || events.onArrow || !m_toggled.contains(events.toggled)))
    {
        if (!m_toggled.erase(events.toggled))
            m_toggled.insert(events.toggled);
    }
    if (isPage && !events.onArrow)
        m_ui.open(events.selected, ImGui::GetIO().KeyCtrl, false);
    if (!events.activated.empty())
        m_ui.open(events.activated);
    if (!events.menu.empty() && !events.menu.starts_with("group:"))
    {
        m_menuPage = events.menu;
        m_openMenu = true;
    }
    ImGui::EndChild();
    drawMenu();
}

void DocsPanel::drawMenu()
{
    if (std::exchange(m_openMenu, false))
        ImGui::OpenPopup("menu");
    if (ImGui::BeginPopup("menu"))
    {
        if (ImGui::MenuItem(tr("common.open").c_str()))
            m_ui.open(m_menuPage);
        if (ImGui::MenuItem(tr("desktop.docs.openInNewTab").c_str()))
            m_ui.open(m_menuPage, true);
        ImGui::EndPopup();
    }
}

} // namespace b2op::ui
