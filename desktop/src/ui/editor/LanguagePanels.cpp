#include "LanguagePanels.h"

#include "CodeEditor.h"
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
        // A file that comes back under the same name is asked about again.
        m_file.clear();
        m_symbols.clear();
        emptyNote(tr("desktop.outline.noFile"), icons::kListTree);
        return;
    }
    if (serverNote(m_ui))
        return;
    const auto now = std::chrono::steady_clock::now();
    const int version = service.version(file);
    if (m_request != 0 && (file != m_file || version != m_requestVersion))
    {
        // No answer comes for a text that changed or a file that is gone.
        service.cancel(m_request);
        m_request = 0;
        m_version = -1;
    }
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
            m_requestVersion = version;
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

void SearchPanel::start(bool replace)
{
    ProjectSearch& search = m_ui.search();
    if (const CodeEditor* editor = m_ui.editorOf(m_ui.activeFile()))
    {
        const lsp::Range selection = editor->selection();
        if (selection.start.line == selection.end.line && selection.start != selection.end)
        {
            const std::string line = editor->line(selection.start.line);
            const std::size_t from = lsp::offsetOf(line, {0, selection.start.column});
            search.options.query.text = line.substr(from, lsp::offsetOf(line, {0, selection.end.column}) - from);
        }
    }
    m_replaceOpen = m_replaceOpen || replace;
    m_showReferences = false;
    m_focus = true;
}

void SearchPanel::askReplaceAll()
{
    const ProjectSearch& search = m_ui.search();
    const std::size_t count = search.replaceable();
    if (count == 0)
        return;
    const std::string& text = search.options.replacement;
    const std::string body =
        text.empty() ? tr("desktop.search.removeAllBody", {{"count", count}, {"files", search.replaceableFiles()}})
                     : tr("desktop.search.replaceAllBody",
                          {{"count", count}, {"files", search.replaceableFiles()}, {"text", text}});
    m_dialogs.confirm({.title = tr("desktop.search.replaceAllTitle"),
                       .body = body,
                       .confirm = tr("desktop.search.replaceOne")},
                      [this, options = search.options](bool yes) {
                          // Only what the user saw and agreed to.
                          if (yes && m_ui.search().options == options)
                              m_ui.search().replaceAll();
                      });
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
    drawFields();
    drawResults();
}

void SearchPanel::drawFields()
{
    ProjectSearch& search = m_ui.search();
    ProjectSearchOptions& o = search.options;
    const float button = iconButtonWidth() + px(4);
    const auto fieldWidth = [&] { return std::max(px(80), ImGui::GetContentRegionAvail().x - 3 * button); };

    beginToolbar("search");
    if (iconButton("toggleReplace", m_replaceOpen ? icons::kChevronDown : icons::kChevronRight,
                   tr("desktop.search.toggleReplace")))
        m_replaceOpen = !m_replaceOpen;
    ImGui::SameLine();
    if (m_focus)
    {
        ImGui::SetKeyboardFocusHere();
        m_focus = false;
    }
    ImGui::SetNextItemWidth(fieldWidth());
    ImGui::InputTextWithHint("##find", tr("desktop.search.find").c_str(), &o.query.text,
                             ImGuiInputTextFlags_AutoSelectAll);
    ImGui::SameLine();
    if (iconButton("case", "Aa", tr("desktop.search.matchCase") + " (Alt+C)", {.active = o.query.matchCase}))
        o.query.matchCase = !o.query.matchCase;
    ImGui::SameLine();
    if (iconButton("word", "W", tr("desktop.search.wholeWord") + " (Alt+W)", {.active = o.query.wholeWord}))
        o.query.wholeWord = !o.query.wholeWord;
    ImGui::SameLine();
    if (iconButton("regex", ".*", tr("desktop.search.regex") + " (Alt+R)", {.active = o.query.regex}))
        o.query.regex = !o.query.regex;
    bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    endToolbar();

    if (m_replaceOpen)
    {
        beginToolbar("replace");
        ImGui::Dummy({iconButtonWidth(), 0});
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fieldWidth());
        ImGui::InputTextWithHint("##replace", tr("desktop.search.replace").c_str(), &o.replacement);
        ImGui::SameLine();
        if (iconButton("preserveCase", "ABC", tr("desktop.search.preserveCase") + " (Alt+P)",
                       {.active = o.query.preserveCase}))
            o.query.preserveCase = !o.query.preserveCase;
        ImGui::SameLine();
        if (iconButton("all", icons::kReplaceAll, tr("desktop.search.replaceAll") + " (Ctrl+Alt+Enter)",
                       {.enabled = search.replaceable() > 0}))
            askReplaceAll();
        focused = focused || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
        endToolbar();
    }

    beginToolbar("details");
    ImGui::Dummy({iconButtonWidth(), 0});
    ImGui::SameLine();
    if (m_detailsOpen)
    {
        ImGui::SetNextItemWidth(fieldWidth());
        ImGui::InputTextWithHint("##include", tr("desktop.search.include").c_str(), &o.include);
    }
    else if (!o.include.empty() || !o.exclude.empty())
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", tr("desktop.search.filtered").c_str());
    }
    toolbarRight(iconButtonWidth());
    if (iconButton("details", icons::kEllipsis, tr("desktop.search.toggleDetails"), {.active = m_detailsOpen}))
        m_detailsOpen = !m_detailsOpen;
    focused = focused || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    endToolbar();
    if (m_detailsOpen)
    {
        beginToolbar("exclude");
        ImGui::Dummy({iconButtonWidth(), 0});
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fieldWidth());
        ImGui::InputTextWithHint("##exclude", tr("desktop.search.exclude").c_str(), &o.exclude);
        focused = focused || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
        endToolbar();
    }

    // The keys of VS Code's search view, while one of its fields has the focus.
    const auto pressed = [](ImGuiKeyChord chord) { return ImGui::IsKeyChordPressed(chord); };
    if (focused)
    {
        if (pressed(ImGuiMod_Alt | ImGuiKey_C))
            o.query.matchCase = !o.query.matchCase;
        if (pressed(ImGuiMod_Alt | ImGuiKey_W))
            o.query.wholeWord = !o.query.wholeWord;
        if (pressed(ImGuiMod_Alt | ImGuiKey_R))
            o.query.regex = !o.query.regex;
        if (m_replaceOpen && pressed(ImGuiMod_Alt | ImGuiKey_P))
            o.query.preserveCase = !o.query.preserveCase;
        if (m_replaceOpen && pressed(ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_Enter))
            askReplaceAll();
    }
    search.update();
}

void SearchPanel::drawResults()
{
    ProjectSearch& search = m_ui.search();
    if (!search.error().empty())
    {
        emptyNote(search.error(), icons::kTriangleAlert);
        return;
    }
    if (search.options.query.text.empty())
    {
        emptyNote(tr("desktop.search.prompt"), icons::kSearch);
        return;
    }
    if (search.results().empty())
    {
        emptyNote(tr("desktop.search.noResults"), icons::kSearch);
        return;
    }
    const std::vector<ProjectSearch::FileResult>& results = search.results();
    const bool allClosed = std::ranges::all_of(
        results, [&](const ProjectSearch::FileResult& r) { return m_closed.contains({r.project, r.path}); });

    beginToolbar("summary");
    ImGui::AlignTextToFramePadding();
    const std::string summary = tr("desktop.search.summary", {{"count", search.total()}, {"files", results.size()}});
    const float buttons = 2 * iconButtonWidth() + px(4);
    ImGui::TextDisabled("%s", fitText(summary, ImGui::GetContentRegionAvail().x - buttons - px(8)).c_str());
    if (search.limited())
        tooltip(tr("desktop.search.limited", {{"count", ProjectSearch::kFileLimit}}));
    toolbarRight(buttons);
    if (iconButton("fold", allClosed ? icons::kChevronsUpDown : icons::kListCollapse,
                   tr(allClosed ? "desktop.search.expandAll" : "desktop.search.collapseAll")))
    {
        for (const ProjectSearch::FileResult& r : results)
        {
            if (allClosed)
                m_closed.erase({r.project, r.path});
            else
                m_closed.insert({r.project, r.path});
        }
    }
    ImGui::SameLine();
    if (iconButton("clear", icons::kListX, tr("desktop.search.clear")))
        search.clear();
    endToolbar();

    using Part = TreeView::Part;
    const bool multipleProjects = m_ui.bench().projects().size() > 1;
    std::vector<TreeView::Row> rows;
    for (std::size_t f = 0; f < results.size(); ++f)
    {
        const ProjectSearch::FileResult& r = results[f];
        const bool open = !m_closed.contains({r.project, r.path});
        const std::size_t slash = r.path.rfind('/');
        std::string where = slash == std::string::npos ? std::string() : r.path.substr(0, slash);
        if (multipleProjects)
        {
            if (const project::OpenProject* project = m_ui.bench().find(r.project))
                where = where.empty() ? project->project().title : project->project().title + "/" + where;
        }
        TreeView::Row file{.id = fmt::format("f:{}", f),
                           .icon = project::foldCase(r.path).ends_with(".py") ? icons::kFileCode : icons::kFile,
                           .folder = true,
                           .open = open,
                           .draggable = false,
                           .hint = std::to_string(r.matches.size()),
                           .tooltip = r.readOnly && m_replaceOpen ? tr("desktop.search.readOnly") : std::string()};
        file.parts = {{slash == std::string::npos ? r.path : r.path.substr(slash + 1)}};
        if (!where.empty())
            file.parts.push_back({"  " + where, Part::Look::Dim});
        if (m_replaceOpen && !r.readOnly)
            file.actions.push_back({"replace", icons::kReplaceAll, tr("desktop.search.replaceInFile")});
        file.actions.push_back({"dismiss", icons::kX, tr("desktop.search.dismiss")});
        rows.push_back(std::move(file));
        if (!open)
            continue;
        for (std::size_t i = 0; i < r.matches.size() && i < 500; ++i)
        {
            const ProjectSearch::Match& m = r.matches[i];
            TreeView::Row row{.id = fmt::format("{}:{}", f, i),
                              .depth = 1,
                              .draggable = false,
                              .hint = std::to_string(m.match.range.start.line + 1)};
            row.parts.push_back({m.preview.substr(0, m.from)});
            const std::string matched = m.preview.substr(m.from, m.to - m.from);
            if (m_replaceOpen && !r.readOnly)
            {
                row.parts.push_back({matched, Part::Look::Removed});
                if (!m.match.replacement.empty())
                    row.parts.push_back({m.match.replacement, Part::Look::Added});
                row.actions.push_back({"replace", icons::kReplace, tr("desktop.search.replaceOne")});
            }
            else
                row.parts.push_back({matched, Part::Look::Match});
            row.parts.push_back({m.preview.substr(m.to)});
            row.actions.push_back({"dismiss", icons::kX, tr("desktop.search.dismiss")});
            rows.push_back(std::move(row));
        }
    }

    ImGui::BeginChild("results", {0, 0}, ImGuiChildFlags_NavFlattened);
    const TreeView::Events events = m_tree.draw("match", rows);
    ImGui::EndChild();

    // Row ids: "f:<file>" or "<file>:<match>".
    const auto parse = [&](const std::string& id) -> std::pair<std::size_t, std::optional<std::size_t>> {
        if (id.starts_with("f:"))
            return {std::stoul(id.substr(2)), std::nullopt};
        const std::size_t colon = id.find(':');
        return {std::stoul(id.substr(0, colon)), std::stoul(id.substr(colon + 1))};
    };
    if (!events.toggled.empty())
    {
        const std::size_t f = parse(events.toggled).first;
        if (f < results.size())
        {
            const std::pair<int, std::string> key{results[f].project, results[f].path};
            if (!m_closed.erase(key))
                m_closed.insert(key);
        }
    }
    if (!events.action.empty())
    {
        const auto [f, match] = parse(events.actionRow);
        if (events.action == "dismiss")
            match ? search.dismissMatch(f, *match) : search.dismissFile(f);
        else if (events.action == "replace")
            match ? search.replaceMatch(f, *match) : search.replaceFile(f);
        m_tree.select({});
        return;
    }
    const std::string& chosen = !events.activated.empty() ? events.activated : events.selected;
    if (!chosen.empty() && !chosen.starts_with("f:"))
    {
        const auto [f, match] = parse(chosen);
        if (f < results.size() && match && *match < results[f].matches.size())
            m_ui.reveal({results[f].disk, results[f].matches[*match].match.range});
    }
}

} // namespace b2op::ui
