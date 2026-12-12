#include "LanguagePanels.h"

#include "CodeTheme.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Paths.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <fmt/format.h>

#include <algorithm>

namespace b2op::ui
{

namespace fs = std::filesystem;
using i18n::tr;
using Status = lsp::LanguageService::Status;

namespace
{

/// "main.py · Robot" for a file of a project, else its path.
std::string fileLabel(LanguageUi& ui, const fs::path& file)
{
    const auto [project, path] = ui.fileOf(file);
    const project::OpenProject* open = ui.bench().find(project);
    if (!open)
        return base::pathToUtf8(file);
    return ui.bench().projects().size() > 1 ? path + "  ·  " + open->project().title : path;
}

const char* symbolIcon(lsp::SymbolKind kind)
{
    using K = lsp::SymbolKind;
    switch (kind)
    {
    case K::Class:
    case K::Struct:
    case K::Interface:
    case K::Enum:
        return icons::kBox;
    case K::Function:
    case K::Method:
    case K::Constructor:
        return icons::kCode;
    case K::Module:
    case K::Namespace:
    case K::Package:
        return icons::kPackage;
    case K::Constant:
    case K::EnumMember:
        return icons::kLock;
    case K::Property:
    case K::Field:
        return icons::kSquare;
    default:
        break;
    }
    return icons::kCircle;
}

/// What the panels show when the server cannot help.
bool serverNote(LanguageUi& ui)
{
    const Status status = ui.service().status();
    if (status == Status::Ready)
        return false;
    if (status == Status::Off)
        emptyNote(tr("desktop.language.notStarted"), icons::kInfo);
    else
        emptyNote(ui.statusText(), ui.statusIsProblem() ? icons::kTriangleAlert : icons::kLoaderCircle);
    return true;
}

} // namespace

// ── Problems ─────────────────────────────────────────────────────────────────────────────────

std::string ProblemsPanel::title() const
{
    return tr("desktop.panels.problems");
}

const char* ProblemsPanel::icon() const
{
    return icons::kCircleAlert;
}

void ProblemsPanel::draw()
{
    const auto& all = m_ui.service().diagnostics();
    std::size_t errors = 0;
    std::size_t warnings = 0;
    for (const auto& [file, list] : all)
    {
        for (const lsp::Diagnostic& d : list)
        {
            errors += d.severity == lsp::Severity::Error ? 1 : 0;
            warnings += d.severity == lsp::Severity::Warning ? 1 : 0;
        }
    }
    if (all.empty())
    {
        if (!serverNote(m_ui))
            emptyNote(tr("desktop.problems.none"), icons::kCircleCheck);
        return;
    }
    beginToolbar("problems");
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", tr("desktop.problems.summary", {{"errors", errors}, {"warnings", warnings}}).c_str());
    endToolbar();

    const CodeTheme& theme = codeTheme();
    std::vector<TreeView::Row> rows;
    std::vector<std::pair<fs::path, const lsp::Diagnostic*>> targets;
    for (const auto& [file, list] : all)
    {
        const bool open = !m_closed[file];
        rows.push_back({.id = "f:" + base::pathToUtf8(file),
                        .label = fileLabel(m_ui, file),
                        .icon = icons::kFileCode,
                        .depth = 0,
                        .folder = true,
                        .open = open,
                        .draggable = false,
                        .hint = std::to_string(list.size())});
        if (!open)
            continue;
        for (const lsp::Diagnostic& d : list)
        {
            const bool error = d.severity == lsp::Severity::Error;
            const bool warning = d.severity == lsp::Severity::Warning;
            const std::string id = fmt::format("d:{}", targets.size());
            targets.emplace_back(file, &d);
            std::string message = d.message.substr(0, d.message.find('\n'));
            rows.push_back({.id = id,
                            .label = message,
                            .icon = error ? icons::kCircleX : warning ? icons::kTriangleAlert : icons::kInfo,
                            .depth = 1,
                            .draggable = false,
                            .hint = tr("desktop.editor.position",
                                       {{"line", d.range.start.line + 1}, {"column", d.range.start.column + 1}}),
                            .iconColour = error ? theme.error : warning ? theme.warning : theme.info,
                            .tooltip = d.code.empty() ? d.message : d.message + "\n[" + d.code + "]"});
        }
    }
    const TreeView::Events events = m_tree.draw("problem", rows);
    if (events.toggled.starts_with("f:"))
    {
        const fs::path file = base::pathFromUtf8(events.toggled.substr(2));
        m_closed[file] = !m_closed[file];
    }
    const std::string& chosen = !events.activated.empty() ? events.activated : events.selected;
    if (chosen.starts_with("d:"))
    {
        const std::size_t index = std::stoul(chosen.substr(2));
        if (index < targets.size())
            m_ui.reveal({targets[index].first, targets[index].second->range});
    }
}

// ── Outline ──────────────────────────────────────────────────────────────────────────────────

std::string OutlinePanel::title() const
{
    return tr("desktop.panels.outline");
}

const char* OutlinePanel::icon() const
{
    return icons::kListTree;
}

void OutlinePanel::draw()
{
    lsp::LanguageService& service = m_ui.service();
    const fs::path& file = m_ui.activeFile();
    if (file.empty())
    {
        emptyNote(tr("desktop.outline.noFile"), icons::kListTree);
        return;
    }
    if (serverNote(m_ui))
        return;
    const auto now = std::chrono::steady_clock::now();
    const int version = service.version(file);
    if (file != m_file)
    {
        m_file = file;
        m_symbols.clear();
        m_version = -1;
    }
    if (version != m_version && m_request == 0)
    {
        if (m_version != -2)
        {
            m_version = -2;
            m_due = now + std::chrono::milliseconds(m_symbols.empty() ? 0 : 400);
        }
        else if (now >= m_due)
        {
            m_request = service.symbols(file, [this, version, file](std::vector<lsp::Symbol> symbols) {
                m_request = 0;
                if (file != m_file)
                    return;
                m_symbols = std::move(symbols);
                m_version = version;
            });
            if (m_request == 0)
                m_version = version;
        }
    }
    if (m_symbols.empty())
    {
        emptyNote(tr("desktop.outline.empty"), icons::kListTree);
        return;
    }
    std::vector<TreeView::Row> rows;
    std::vector<const lsp::Symbol*> targets;
    const std::size_t hidden = m_ui.hiddenLines(file);
    const auto add = [&](auto&& self, const std::vector<lsp::Symbol>& list, int depth) -> void {
        for (const lsp::Symbol& s : list)
        {
            if (s.selection.start.line < hidden)
                continue;
            rows.push_back({.id = std::to_string(targets.size()),
                            .label = s.name,
                            .icon = symbolIcon(s.kind),
                            .depth = depth,
                            .folder = false,
                            .draggable = false,
                            .hint = s.detail});
            targets.push_back(&s);
            self(self, s.children, depth + 1);
        }
    };
    add(add, m_symbols, 0);
    const TreeView::Events events = m_tree.draw("symbol", rows);
    const std::string& chosen = !events.activated.empty() ? events.activated : events.selected;
    if (!chosen.empty())
    {
        const std::size_t index = std::stoul(chosen);
        if (index < targets.size())
            m_ui.reveal({file, targets[index]->selection});
        m_tree.select({});
    }
}

// ── Search ───────────────────────────────────────────────────────────────────────────────────

std::string SearchPanel::title() const
{
    return tr("desktop.panels.search");
}

const char* SearchPanel::icon() const
{
    return icons::kSearch;
}

void SearchPanel::search()
{
    project::Workbench& bench = m_ui.bench();
    bool changed = !(m_searched == m_query) || m_searchedReplacement != m_replacement;
    for (const auto& open : bench.projects())
    {
        const auto it = m_revisions.find(open->id());
        changed = changed || it == m_revisions.end() || it->second != open->revision();
    }
    changed = changed || m_revisions.size() != bench.projects().size();
    if (!changed)
        return;
    m_searched = m_query;
    m_searchedReplacement = m_replacement;
    m_revisions.clear();
    m_results.clear();
    m_total = 0;
    m_error.clear();
    for (const auto& open : bench.projects())
    {
        m_revisions[open->id()] = open->revision();
        if (m_query.text.empty())
            continue;
        for (const project::ProjectFile& file : open->project().files)
        {
            if (file.binary)
                continue;
            base::Result<std::vector<SearchMatch>> found = findMatches(file.content, m_query, m_replacement, 2000);
            if (!found)
            {
                m_error = tr("desktop.search.badPattern");
                return;
            }
            if (found->empty())
                continue;
            FileResult result{open->id(), file.path, m_ui.pathOf(open->id(), file.path), std::move(*found), {}};
            for (const SearchMatch& m : result.matches)
                result.lines.push_back(std::string(base::trim(lsp::lineOf(file.content, m.range.start.line))));
            m_total += result.matches.size();
            m_results.push_back(std::move(result));
        }
    }
}

void SearchPanel::replaceAll()
{
    project::Workbench& bench = m_ui.bench();
    for (const FileResult& result : m_results)
    {
        const project::OpenProject* open = bench.find(result.project);
        const project::ProjectFile* file = open ? open->project().file(result.path) : nullptr;
        if (!file || open->isReadOnly())
            continue;
        bench.setText(result.project, result.path, replaceMatches(file->content, result.matches), false);
    }
    m_revisions.clear();
}

void SearchPanel::drawReferences()
{
    const LanguageUi::References& refs = m_ui.references();
    beginToolbar("references");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("desktop.search.references", {{"name", refs.title}, {"count", refs.locations.size()}}).c_str());
    ImGui::SameLine();
    toolbarRight(iconButtonWidth());
    if (iconButton("back", icons::kX, tr("workspace.close")))
        m_showReferences = false;
    endToolbar();
    if (refs.locations.empty())
    {
        emptyNote(tr("desktop.search.noReferences"), icons::kSearch);
        return;
    }
    std::vector<TreeView::Row> rows;
    std::vector<const lsp::Location*> targets;
    fs::path current;
    for (const lsp::Location& l : refs.locations)
    {
        if (l.file != current)
        {
            current = l.file;
            rows.push_back({.id = "f:" + base::pathToUtf8(l.file),
                            .label = fileLabel(m_ui, l.file),
                            .icon = icons::kFileCode,
                            .folder = true,
                            .open = true,
                            .draggable = false});
        }
        const std::string* text = m_ui.service().text(l.file);
        std::string line = text ? std::string(base::trim(lsp::lineOf(*text, l.range.start.line))) : std::string();
        rows.push_back({.id = std::to_string(targets.size()),
                        .label = line.empty() ? base::pathToUtf8(l.file.filename()) : line,
                        .depth = 1,
                        .draggable = false,
                        .hint = std::to_string(l.range.start.line + 1)});
        targets.push_back(&l);
    }
    const TreeView::Events events = m_tree.draw("reference", rows);
    const std::string& chosen = !events.activated.empty() ? events.activated : events.selected;
    if (!chosen.empty() && !chosen.starts_with("f:"))
    {
        const std::size_t index = std::stoul(chosen);
        if (index < targets.size())
            m_ui.reveal({targets[index]->file, targets[index]->range});
        m_tree.select({});
    }
}

void SearchPanel::draw()
{
    if (m_ui.references().revision != m_referencesSeen)
    {
        m_referencesSeen = m_ui.references().revision;
        m_showReferences = true;
    }
    if (m_showReferences)
    {
        drawReferences();
        return;
    }
    beginToolbar("search");
    if (iconButton("toggleReplace", m_replaceOpen ? icons::kChevronDown : icons::kChevronRight,
                   tr("desktop.search.toggleReplace")))
        m_replaceOpen = !m_replaceOpen;
    ImGui::SameLine();
    const float buttons = 3 * (iconButtonWidth() + ImGui::GetStyle().ItemSpacing.x);
    ImGui::SetNextItemWidth(std::max(px(80), ImGui::GetContentRegionAvail().x - buttons));
    ImGui::InputTextWithHint("##find", tr("desktop.search.find").c_str(), &m_query.text);
    ImGui::SameLine();
    if (iconButton("case", "Aa", tr("desktop.search.matchCase"), {.active = m_query.matchCase}))
        m_query.matchCase = !m_query.matchCase;
    ImGui::SameLine();
    if (iconButton("word", "ab", tr("desktop.search.wholeWord"), {.active = m_query.wholeWord}))
        m_query.wholeWord = !m_query.wholeWord;
    ImGui::SameLine();
    if (iconButton("regex", ".*", tr("desktop.search.regex"), {.active = m_query.regex}))
        m_query.regex = !m_query.regex;
    endToolbar();
    if (m_replaceOpen)
    {
        beginToolbar("replace");
        ImGui::Dummy({iconButtonWidth(), 0});
        ImGui::SameLine();
        ImGui::SetNextItemWidth(std::max(px(80), ImGui::GetContentRegionAvail().x - iconButtonWidth() -
                                                     ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputTextWithHint("##replace", tr("desktop.search.replace").c_str(), &m_replacement);
        ImGui::SameLine();
        if (iconButton("all", icons::kCheck, tr("desktop.search.replaceAll"), {.enabled = m_total > 0}))
            replaceAll();
        endToolbar();
    }
    search();
    if (!m_error.empty())
    {
        emptyNote(m_error, icons::kTriangleAlert);
        return;
    }
    if (m_query.text.empty())
    {
        emptyNote(tr("desktop.search.prompt"), icons::kSearch);
        return;
    }
    if (m_results.empty())
    {
        emptyNote(tr("desktop.search.noResults"), icons::kSearch);
        return;
    }
    ImGui::TextDisabled("%s", tr("desktop.search.summary", {{"count", m_total}, {"files", m_results.size()}}).c_str());
    std::vector<TreeView::Row> rows;
    std::vector<std::pair<const FileResult*, std::size_t>> targets;
    for (const FileResult& r : m_results)
    {
        rows.push_back({.id = "f:" + std::to_string(rows.size()),
                        .label = fileLabel(m_ui, r.disk),
                        .icon = icons::kFile,
                        .folder = true,
                        .open = true,
                        .draggable = false,
                        .hint = std::to_string(r.matches.size())});
        for (std::size_t i = 0; i < r.matches.size() && i < 500; ++i)
        {
            std::string label = r.lines[i];
            if (m_replaceOpen && !m_replacement.empty())
                label += "  →  " + r.matches[i].replacement;
            rows.push_back({.id = std::to_string(targets.size()),
                            .label = std::move(label),
                            .depth = 1,
                            .draggable = false,
                            .hint = std::to_string(r.matches[i].range.start.line + 1)});
            targets.emplace_back(&r, i);
        }
    }
    const TreeView::Events events = m_tree.draw("match", rows);
    const std::string& chosen = !events.activated.empty() ? events.activated : events.selected;
    if (!chosen.empty() && !chosen.starts_with("f:"))
    {
        const std::size_t index = std::stoul(chosen);
        if (index < targets.size())
        {
            const auto& [result, match] = targets[index];
            m_ui.reveal({result->disk, result->matches[match].range});
        }
        m_tree.select({});
    }
}

} // namespace b2op::ui
