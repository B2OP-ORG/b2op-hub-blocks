#include "LanguageUi.h"

#include "CodeEditor.h"
#include "TextSearch.h"
#include "base/Files.h"
#include "docs/DocsUi.h"
#include "docs/Pictures.h"
#include "base/Log.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "base/ToolLocator.h"
#include "i18n/Translations.h"
#include "projects/FileDocument.h"
#include "projects/ProjectUi.h"
#include "project/Paths.h"
#include "remote/Edit.h"
#include "scene/Codegen.h"
#include "scene/Model.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <imgui.h>

#include <algorithm>
#include <utility>

namespace b2op::ui
{

namespace fs = std::filesystem;
using i18n::tr;
using Status = lsp::LanguageService::Status;

namespace
{

bool isPython(const project::ProjectFile& file)
{
    return !file.binary && project::foldCase(file.path).ends_with(".py");
}

/// A file outside the projects (a stub), shown read-only for "go to definition".
class StubDocument final : public Document
{
  public:
    StubDocument(LanguageUi& ui, fs::path file) : m_ui(ui), m_file(std::move(file))
    {
        base::Result<std::string> text = base::readFile(m_file);
        CodeEditor::Options options;
        options.readOnly = true;
        options.fontSize = static_cast<float>(m_ui.settings().get(settings::kFontSize));
        m_editor.setOptions(options);
        m_editor.setText(text ? *text : std::string());
    }

    std::string id() const override { return "stub:" + base::pathToUtf8(m_file); }
    std::string title() const override { return base::pathToUtf8(m_file.filename()); }
    const char* icon() const override { return icons::kFileCode; }
    bool isModified() const override { return false; }
    bool asksBeforeClosing() const override { return false; }
    void draw() override
    {
        if (m_reveal)
        {
            m_editor.select(*m_reveal);
            m_editor.focus();
            m_reveal.reset();
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(10), px(6)});
        ImGui::BeginChild("note", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::TextDisabled("%s  %s", icons::kLock, base::pathToUtf8(m_file).c_str());
        ImGui::EndChild();
        ImGui::PopStyleVar();
        m_editor.draw("##stub");
    }
    void reveal(lsp::Range range) { m_reveal = range; }
    bool help() override
    {
        if (!m_ui.docs())
            return false;
        // The place is its own definition.
        const lsp::Position at = m_editor.cursor();
        m_ui.docs()->helpForName(m_editor.nameAt(at), {{m_file, {at, at}}});
        return true;
    }

  private:
    LanguageUi& m_ui;
    fs::path m_file;
    CodeEditor m_editor;
    std::optional<lsp::Range> m_reveal;
};

} // namespace

LanguageUi::LanguageUi(Needs needs) : m_needs(std::move(needs))
{
    std::function<base::Result<lsp::LanguageService::Setup>()> setup = m_needs.setup;
    if (!setup)
    {
        const base::Paths& paths = m_needs.paths;
        std::map<base::Tool, fs::path> tools = m_needs.settings.tools();
        setup = [paths, tools]() -> base::Result<lsp::LanguageService::Setup> {
            base::ToolLocator::Options options;
            options.settings = tools;
            options.bundledTools = paths.tools;
            const base::ToolLookup found = base::ToolLocator(std::move(options)).locate(base::Tool::Ty);
            if (!found.tool)
                return base::fail(found.tool.error());
            if (!paths.resources)
                return base::fail("desktop.errors.fileRead", "no resources", {{"file", "stubs"}});
            base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(*paths.resources / "stubs", paths.cache / "lsp");
            if (!stubs)
                return base::fail(stubs.error());
            return lsp::LanguageService::Setup{{found.tool->program, {"server"}, {}}, *stubs, found.tool->version.toString()};
        };
    }
    m_service = std::make_unique<lsp::LanguageService>(lsp::LanguageService::Needs{
        .queue = m_needs.queue,
        .setup = std::move(setup),
        .cache = m_needs.paths.cache / "lsp",
        .restart = {},
        .onChange = [this] { onServiceChange(); },
    });
}

LanguageUi::~LanguageUi()
{
    m_service.reset();
}

void LanguageUi::ensureStarted()
{
    if (std::exchange(m_quiet, false))
        onServiceChange();
    start();
}

fs::path LanguageUi::snippetFolder() const
{
    return (m_needs.paths.cache / "lsp" / "docs").lexically_normal();
}

fs::path LanguageUi::addSnippet(const std::string& source)
{
    // The server sees files only that exist. The same code is the same file, in every window.
    const fs::path file = snippetFolder() / (base::sha256Hex(source).substr(0, 16) + ".py");
    if (const auto known = m_snippets.find(file); known != m_snippets.end())
    {
        ++known->second;
        return file;
    }
    if (base::readFile(file).value_or("") != source && !base::writeFile(file, source))
        return {};
    m_snippets[file] = 1;
    if (!std::exchange(m_hasSnippets, true))
        prepareSnippetFolder();
    if (!m_started)
        m_quiet = true;
    syncProjects();
    m_service->setExample(file, source);
    start();
    return file;
}

void LanguageUi::prepareSnippetFolder()
{
    if (!m_needs.paths.resources)
        return;
    const fs::path sources = docs::pictureSources(*m_needs.paths.resources);
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(sources / "screens", ec))
    {
        const base::Result<scene::SceneDoc> doc = scene::parseScene(base::readFile(entry.path()).value_or(""));
        if (!doc)
            continue;
        const std::string name = base::pathToUtf8(entry.path().stem());
        const std::string text = scene::sceneToPython(*doc, name);
        const fs::path file = snippetFolder() / (name + ".py");
        if (base::readFile(file).value_or("") != text && !base::writeFile(file, text))
            base::log::warning("Cannot write {}", base::pathToUtf8(file));
    }
    project::ProjectFile controller;
    controller.path = "controller.remote";
    controller.content = base::readFile(sources / "app" / "controller.remote").value_or("");
    syncRemote(snippetFolder(), {controller});
}

void LanguageUi::removeSnippet(const fs::path& file)
{
    const auto known = m_snippets.find(file);
    if (known == m_snippets.end() || --known->second > 0)
        return;
    m_snippets.erase(known);
    m_service->removeFile(file);
}

void LanguageUi::start()
{
    if (m_started)
        return;
    m_started = true;
    syncProjects();
    m_service->start();
}

void LanguageUi::restart()
{
    m_started = true;
    m_quiet = false;
    m_noticeShown = false;
    m_service->restart();
}

void LanguageUi::onServiceChange()
{
    if (m_quiet)
        return;
    const Status status = m_service->status();
    if ((status == Status::Missing || status == Status::Failed) && !m_noticeShown)
    {
        m_noticeShown = true;
        if (status == Status::Missing)
            m_needs.notices.show(NoticeKind::Info, tr("desktop.language.missingNotice"));
        else
        {
            const std::string error = m_service->problem() ? tr(*m_service->problem()) : std::string();
            m_needs.notices.show(NoticeKind::Error, tr("desktop.language.failedNotice", {{"error", error}}));
        }
    }
    if (status == Status::Ready)
        m_noticeShown = false;
}

fs::path LanguageUi::pathOf(int project, const std::string& file) const
{
    const project::OpenProject* open = m_needs.bench.find(project);
    if (!open)
        return {};
    return (open->folder() / base::pathFromUtf8(file)).lexically_normal();
}

std::pair<int, std::string> LanguageUi::fileOf(const fs::path& file) const
{
    const fs::path normal = file.lexically_normal();
    for (const auto& open : m_needs.bench.projects())
    {
        const fs::path relative = normal.lexically_relative(open->folder().lexically_normal());
        if (relative.empty() || *relative.begin() == "..")
            continue;
        const std::u8string generic = relative.generic_u8string();
        const std::string path(generic.begin(), generic.end());
        if (open->project().file(path))
            return {open->id(), path};
    }
    return {0, {}};
}

std::size_t LanguageUi::hiddenLines(const fs::path& file) const
{
    const auto [project, path] = fileOf(file);
    const project::OpenProject* open = m_needs.bench.find(project);
    const project::ProjectFile* f = open ? open->project().file(path) : nullptr;
    if (!f)
        return 0;
    std::string_view header;
    if (project::isSceneFile(*f))
        header = project::splitSceneHeader(f->content).header;
    else if (open->project().mode(*f) == project::FileMode::Blocks)
        header = project::splitBlocksHeader(f->content).header;
    if (header.empty())
        return 0;
    return 1 + static_cast<std::size_t>(std::ranges::count(header, '\n'));
}

void LanguageUi::syncProjects()
{
    std::vector<fs::path> folders;
    std::set<int> alive;
    for (const auto& open : m_needs.bench.projects())
    {
        alive.insert(open->id());
        folders.push_back(open->folder());
    }
    // Projects that closed, or whose folder was renamed: their files go first.
    for (auto it = m_folders.begin(); it != m_folders.end();)
    {
        const project::OpenProject* open = m_needs.bench.find(it->first);
        if (!open || open->folder() != it->second)
        {
            m_service->syncFiles(it->second, {});
            m_synced.erase(it->first);
            it = m_folders.erase(it);
        }
        else
            ++it;
    }
    if (m_hasSnippets)
        folders.push_back(snippetFolder());
    m_service->setFolders(folders);
    for (const auto& open : m_needs.bench.projects())
    {
        const auto synced = m_synced.find(open->id());
        // Again once saved: a new file is on disk only then, and the server opens it only then.
        const std::pair state{open->revision(), open->isDirty()};
        if (synced != m_synced.end() && synced->second == state)
            continue;
        m_synced[open->id()] = state;
        m_folders[open->id()] = open->folder();
        // A file that is gone may come back under the same name, and is not on disk at first.
        std::erase_if(m_onDisk, [&](const fs::path& path) {
            const auto [project, name] = fileOf(path);
            const fs::path relative = path.lexically_relative(open->folder().lexically_normal());
            return project == 0 && !relative.empty() && *relative.begin() != "..";
        });
        std::vector<lsp::LanguageService::File> files;
        for (const project::ProjectFile& file : open->project().files)
        {
            if (!isPython(file))
                continue;
            const fs::path path = (open->folder() / base::pathFromUtf8(file.path)).lexically_normal();
            if (!m_onDisk.contains(path))
            {
                std::error_code ec;
                if (fs::exists(path, ec))
                    m_onDisk.insert(path);
            }
            files.push_back({path, file.content, m_onDisk.contains(path)});
        }
        m_service->syncFiles(open->folder(), files);
        syncRemote(open->folder(), open->project().files);
    }
}

void LanguageUi::syncRemote(const fs::path& folder, const std::vector<project::ProjectFile>& files)
{
    // src/remote/sync.ts: the firmware's remote.pyi with the project's controls as typed
    // attributes, so `remote.speed` completes and is checked.
    if (!m_remoteBase)
    {
        m_remoteBase = std::string();
        if (m_needs.paths.resources)
            if (base::Result<std::string> text = base::readFile(*m_needs.paths.resources / "stubs" / "remote.pyi"))
                m_remoteBase = std::move(*text);
    }
    if (m_remoteBase->empty())
        return;
    std::vector<lsp::RemoteControl> controls;
    for (const remote::Symbol& s : remote::projectSymbols(files))
    {
        if (s.role != "control")
            continue;
        const char* type = s.type == remote::ValueType::Float  ? "float"
                           : s.type == remote::ValueType::Bool ? "bool"
                           : s.type == remote::ValueType::Str  ? "str"
                                                               : "int";
        controls.push_back({s.name, type, i18n::tr("remote.kinds." + s.kind), s.id, s.file});
    }
    m_service->setRemoteControls(folder, *m_remoteBase, controls);
}

void LanguageUi::update()
{
    updateSearch();
    updateActiveFile();
    if (!m_started)
        return;
    syncProjects();
}

void LanguageUi::updateActiveFile()
{
    if (!m_activeFile.empty() && editorOf(m_activeFile))
        return;
    // Its editor closed, or the file was deleted or renamed: the document that is in front now
    // counts, even when a panel has the focus.
    m_activeFile.clear();
    const auto* document = dynamic_cast<const FileDocument*>(m_needs.editors.active());
    if (!document)
        return;
    fs::path file = pathOf(document->project(), document->path());
    if (!file.empty() && editorOf(file))
        m_activeFile = std::move(file);
}

void LanguageUi::updateSearch()
{
    const bool open = m_needs.panels.isOpen("search");
    if (open)
        m_search.update();
    const unsigned wanted = open ? m_search.revision() : 0;
    if (wanted == m_highlighted && !m_editorsChanged)
        return;
    m_highlighted = wanted;
    m_editorsChanged = false;
    for (const auto& [file, editor] : m_editors)
    {
        std::vector<lsp::Range> shown;
        if (open)
        {
            const std::size_t hidden = hiddenLines(file);
            for (lsp::Range range : m_search.rangesIn(file))
            {
                if (range.start.line < hidden)
                    continue;
                range.start.line -= hidden;
                range.end.line -= hidden;
                shown.push_back(range);
            }
        }
        editor->setSearchHighlights(shown);
    }
}

void LanguageUi::tick(std::chrono::steady_clock::time_point now)
{
    m_service->tick(now);
}

std::optional<std::chrono::steady_clock::time_point> LanguageUi::nextWake() const
{
    return m_service->nextWake();
}

void LanguageUi::addEditor(const fs::path& file, CodeEditor* editor)
{
    removeEditor(editor);
    m_editors.emplace(file.lexically_normal(), editor);
    m_editorsChanged = true;
}

void LanguageUi::removeEditor(CodeEditor* editor)
{
    for (auto it = m_editors.begin(); it != m_editors.end();)
        it = it->second == editor ? m_editors.erase(it) : std::next(it);
}

CodeEditor* LanguageUi::editorOf(const fs::path& file) const
{
    const auto it = m_editors.find(file.lexically_normal());
    return it == m_editors.end() ? nullptr : it->second;
}

void LanguageUi::reveal(const SourceLocation& location)
{
    const auto [project, path] = fileOf(location.file);
    if (project != 0 && m_projects)
    {
        m_projects->openFile(project, path);
        const std::string id = m_projects->documentOf(project, path);
        if (auto* document = dynamic_cast<FileDocument*>(m_needs.editors.document(id)))
        {
            const std::size_t hidden = hiddenLines(location.file);
            lsp::Range range = location.range;
            range.start.line = range.start.line >= hidden ? range.start.line - hidden : 0;
            range.end.line = range.end.line >= hidden ? range.end.line - hidden : 0;
            document->reveal(range);
        }
        return;
    }
    auto document = std::make_unique<StubDocument>(*this, location.file);
    StubDocument* stub = document.get();
    const std::string id = document->id();
    m_needs.editors.open(std::move(document));
    if (auto* shown = dynamic_cast<StubDocument*>(m_needs.editors.document(id)))
        stub = shown;
    stub->reveal(location.range);
}

void LanguageUi::applyEdit(const lsp::WorkspaceEdit& edit)
{
    for (const auto& [file, edits] : edit.files)
    {
        const std::size_t hidden = hiddenLines(file);
        if (CodeEditor* editor = editorOf(file); editor && !editor->options().readOnly)
        {
            std::vector<lsp::TextEdit> shifted;
            for (lsp::TextEdit e : edits)
            {
                if (e.range.start.line < hidden)
                    continue;
                e.range.start.line -= hidden;
                e.range.end.line -= hidden;
                shifted.push_back(std::move(e));
            }
            editor->applyEdits(std::move(shifted));
            continue;
        }
        const auto [project, path] = fileOf(file);
        const project::OpenProject* open = m_needs.bench.find(project);
        const project::ProjectFile* f = open ? open->project().file(path) : nullptr;
        if (!f || open->isReadOnly())
            continue;
        std::vector<SearchMatch> matches;
        for (const lsp::TextEdit& e : edits)
            matches.push_back({e.range, e.newText});
        m_needs.bench.setContent(project, path, replaceMatches(f->content, matches));
    }
}

void LanguageUi::showReferences(std::string title, std::vector<lsp::Location> locations)
{
    m_references.title = std::move(title);
    m_references.locations = std::move(locations);
    ++m_references.revision;
    m_needs.panels.show("search");
}

std::string LanguageUi::statusText() const
{
    switch (m_service->status())
    {
    case Status::Off:
        return tr("desktop.language.statusOff");
    case Status::Locating:
        return tr("desktop.language.statusLocating");
    case Status::Missing:
        return tr("desktop.language.statusMissing");
    case Status::Starting:
        return tr("desktop.language.statusStarting");
    case Status::Ready:
        return m_service->serverName();
    case Status::Waiting:
        return tr("desktop.language.statusWaiting");
    case Status::Failed:
        break;
    }
    return tr("desktop.language.statusFailed");
}

bool LanguageUi::statusIsProblem() const
{
    const Status status = m_service->status();
    return status == Status::Missing || status == Status::Failed || status == Status::Waiting;
}

} // namespace b2op::ui
