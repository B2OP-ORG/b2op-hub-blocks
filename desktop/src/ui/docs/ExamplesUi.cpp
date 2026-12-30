#include "ExamplesUi.h"

#include "DocsUi.h"
#include "base/Strings.h"
#include "docs/Search.h"
#include "editor/CodeEditor.h"
#include "editor/EditorOptions.h"
#include "i18n/Translations.h"
#include "project/Project.h"
#include "projects/ProjectUi.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui.h>

#include <algorithm>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

namespace
{

/// Start of the ids of the temporary projects that examples run in.
constexpr std::string_view kProjectId = "b2op-example-";

} // namespace

// ── ExamplesUi ───────────────────────────────────────────────────────────────────────────

const std::vector<docs::Example>* ExamplesUi::examples()
{
    if (!std::exchange(m_asked, true))
        m_thread.post([folder = m_needs.folder, &queue = m_needs.queue, self = std::weak_ptr(m_self)] {
            queue.post([self, read = docs::loadExamples(folder)]() mutable {
                if (const std::shared_ptr<ExamplesUi*> ui = self.lock())
                    (*ui)->m_examples = std::move(read);
            });
        });
    return m_examples && *m_examples ? &**m_examples : nullptr;
}

const docs::Example* ExamplesUi::find(const std::string& id)
{
    const std::vector<docs::Example>* all = examples();
    if (!all)
        return nullptr;
    const auto found = std::ranges::find(*all, id, &docs::Example::id);
    return found == all->end() ? nullptr : &*found;
}

void ExamplesUi::drawMissing()
{
    if (m_examples && !*m_examples)
        warningBox(tr("desktop.examples.damaged", {{"error", tr(m_examples->error())}}));
    else
        emptyNote(tr("common.loading"), icons::kLoaderCircle);
}

void ExamplesUi::open(const std::string& id, bool takeFocus)
{
    if (auto* shown = dynamic_cast<ExampleDocument*>(m_needs.editors.document(ExampleDocument::kId)))
    {
        shown->show(id);
        m_needs.editors.activate(ExampleDocument::kId, takeFocus);
        return;
    }
    m_needs.editors.open(std::make_unique<ExampleDocument>(*this, id), takeFocus);
}

std::string ExamplesUi::shown() const
{
    const auto* shown = dynamic_cast<const ExampleDocument*>(m_needs.editors.document(ExampleDocument::kId));
    return shown ? shown->example() : std::string();
}

std::vector<project::NewFile> ExamplesUi::filesOf(const docs::Example& example)
{
    std::vector<project::NewFile> files;
    for (const docs::Example::File& file : example.files)
        files.push_back({file.path, file.content});
    return files;
}

bool ExamplesUi::canRun() const
{
    return !m_needs.runner.runnable().empty();
}

void ExamplesUi::run(const docs::Example& example)
{
    // A project of its own in memory. The same id every time: the hub's files of the last run
    // are replaced, and only changed ones are sent.
    project::Project temporary = project::newProject(example.title, project::FileMode::Python);
    temporary.id = std::string(kProjectId) + example.id;
    temporary.files.clear();
    std::vector<project::NewFile> files = filesOf(example);
    if (!example.folder)
        files.front().path = "main.py";
    project::mergeFiles(temporary, files, true);
    m_needs.runner.runFile(m_needs.projects.bench().openTemporary(std::move(temporary)), "main.py");
}

bool ExamplesUi::openSource(const project::OpenProject& project, const std::string& file, int line)
{
    const std::string& id = project.project().id;
    const docs::Example* example = project.isTemporary() && id.starts_with(kProjectId) ? find(id.substr(kProjectId.size())) : nullptr;
    if (!example)
        return false;
    // On the hub it is "/sd/<folder>/main.py". A single file runs as main.py whatever its name.
    const auto isFile = [&](const std::string& path) { return file == path || file.ends_with("/" + path); };
    for (std::size_t i = 0; i < example->files.size(); ++i)
    {
        if (!isFile(example->folder ? example->files[i].path : "main.py"))
            continue;
        open(example->id);
        dynamic_cast<ExampleDocument&>(*m_needs.editors.document(ExampleDocument::kId))
            .reveal(i, {line > 0 ? static_cast<std::size_t>(line - 1) : 0, 0});
        return true;
    }
    return false;
}

void ExamplesUi::createProject(const docs::Example& example)
{
    std::vector<project::NewFile> files = filesOf(example);
    if (!example.folder)
        files.front().path = "main.py";
    m_needs.projects.createFrom(example.title, std::move(files));
}

int ExamplesUi::targetProject() const
{
    const int project = m_needs.projects.activeProject();
    const project::OpenProject* open = m_needs.projects.bench().find(project);
    return open && !open->isReadOnly() ? project : 0;
}

void ExamplesUi::addTo(const docs::Example& example, int project)
{
    m_needs.projects.addFiles(project, filesOf(example));
}

void ExamplesUi::copy(const docs::Example& example)
{
    ImGui::SetClipboardText(example.files.front().content.c_str());
    m_needs.projects.notices().show(NoticeKind::Success, tr("docs.copied"));
}

std::string ExamplesUi::missing(const docs::Example& example) const
{
    const device::Session* hub = m_needs.devices.active();
    // Before it has said what it is, nothing is known.
    if (!hub || !hub->has(device::Part::Program))
        return {};
    std::string list;
    for (const std::string& feature : example.needs)
    {
        if (!std::ranges::contains(hub->profile().features, feature))
            list += (list.empty() ? "" : ", ") + tr("toolbox.features." + feature);
    }
    return list;
}

void ExamplesUi::drawMenu(const docs::Example& example)
{
    const auto item = [](const char* icon, const std::string& label, bool enabled = true) {
        return ImGui::MenuItem((std::string(icon) + "  " + label).c_str(), nullptr, false, enabled);
    };
    if (item(icons::kEye, tr("examples.preview")))
        open(example.id);
    if (item(icons::kPlay, tr("desktop.examples.run"), canRun()))
        run(example);
    ImGui::Separator();
    if (item(icons::kFolderPlus, tr(example.folder ? "examples.openAsProject" : "examples.openAsProjectMain")))
        createProject(example);
    const int target = targetProject();
    if (item(icons::kFilePlus, tr(example.folder ? "examples.addFilesToCurrent" : "examples.addToCurrent"), target != 0))
        addTo(example, target);
    // Others that are open.
    std::vector<const project::OpenProject*> others;
    for (const auto& open : m_needs.projects.bench().projects())
    {
        if (open->id() != target && !open->isReadOnly())
            others.push_back(open.get());
    }
    if (ImGui::BeginMenu((std::string(icons::kFolderInput) + "  " + tr("examples.addToOther")).c_str(), !others.empty()))
    {
        int chosen = 0;
        for (const project::OpenProject* open : others)
        {
            if (ImGui::MenuItem((open->project().title + "##" + std::to_string(open->id())).c_str()))
                chosen = open->id();
        }
        ImGui::EndMenu();
        if (chosen != 0)
            addTo(example, chosen);
    }
    ImGui::Separator();
    if (item(icons::kCopy, tr("examples.copyCode"), !example.folder))
        copy(example);
}

// ── ExampleDocument ──────────────────────────────────────────────────────────────────────

ExampleDocument::ExampleDocument(ExamplesUi& ui, std::string example)
    : m_ui(ui), m_example(std::move(example)), m_editor(std::make_unique<CodeEditor>())
{
    m_editor->setPython(true);
}

ExampleDocument::~ExampleDocument() = default;

std::string ExampleDocument::title() const
{
    const docs::Example* example = m_ui.find(m_example);
    return example ? example->title : tr("desktop.examples.title");
}

const char* ExampleDocument::icon() const
{
    return icons::kLightbulb;
}

bool ExampleDocument::help()
{
    m_ui.docs().helpForName(m_editor->nameAt(m_editor->cursor()), {});
    return true;
}

void ExampleDocument::show(std::string example)
{
    if (example == m_example)
        return;
    m_example = std::move(example);
    m_file.reset();
}

void ExampleDocument::showFile(const docs::Example& example, std::size_t index)
{
    m_file = index;
    m_editor->setText(example.files[index].content);
}

void ExampleDocument::reveal(std::size_t file, lsp::Position position)
{
    const docs::Example* example = m_ui.find(m_example);
    if (!example || file >= example->files.size())
        return;
    if (m_file != file)
        showFile(*example, file);
    m_editor->setCursor(position);
}

void ExampleDocument::draw()
{
    const docs::Example* example = m_ui.find(m_example);
    if (!example)
    {
        m_ui.drawMissing();
        return;
    }
    const CodeEditor::Options options = editorOptions(m_ui.projects().settings(), true);
    if (!(options == m_editor->options()))
        m_editor->setOptions(options);
    if (!m_file)
        showFile(*example, 0);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(10), px(8)});
    ImGui::BeginChild("about", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    if (!example->description.empty())
        helpText(example->description);
    // As many in a line as fit.
    const float right = ImGui::GetContentRegionAvail().x;
    float used = 0;
    const auto action = [&](const char* id, const std::string& label, const ButtonLook& look) {
        const float width = buttonWidth(label, look);
        if (used > 0 && used + ImGui::GetStyle().ItemSpacing.x + width <= right)
            ImGui::SameLine();
        else
            used = 0;
        used += width + (used > 0 ? ImGui::GetStyle().ItemSpacing.x : 0);
        return button(label + "##" + id, look);
    };
    const bool canRun = m_ui.canRun();
    const std::string noHub = tr("desktop.examples.noHub");
    if (action("run", tr("desktop.examples.run"),
               {.kind = ButtonKind::Primary, .icon = icons::kPlay, .small = true, .enabled = canRun, .tooltip = canRun ? nullptr : noHub.c_str()}))
        m_ui.run(*example);
    if (action("project", tr("examples.openAsProject"), {.icon = icons::kFolderPlus, .small = true}))
        m_ui.createProject(*example);
    const int target = m_ui.targetProject();
    if (action("add", tr(example->folder ? "examples.addFilesToCurrent" : "examples.addToCurrent"),
               {.icon = icons::kFilePlus, .small = true, .enabled = target != 0}))
        m_ui.addTo(*example, target);
    if (action("copy", tr("examples.copyCode"), {.icon = icons::kCopy, .small = true}))
    {
        ImGui::SetClipboardText(m_editor->text().c_str());
        m_ui.projects().notices().show(NoticeKind::Success, tr("docs.copied"));
    }
    if (const std::string missing = m_ui.missing(*example); !missing.empty())
        warningBox(tr("desktop.examples.missing", {{"features", missing}}));
    if (example->files.size() > 1)
    {
        used = 0;
        for (std::size_t i = 0; i < example->files.size(); ++i)
        {
            const std::string& path = example->files[i].path;
            if (action(path.c_str(), path, {.kind = i == *m_file ? ButtonKind::Default : ButtonKind::Muted, .icon = icons::kFileCode, .small = true}))
                showFile(*example, i);
        }
    }
    ImGui::EndChild();
    m_editor->draw("##example");
}

// ── ExamplesPanel ────────────────────────────────────────────────────────────────────────

std::string ExamplesPanel::title() const
{
    return tr("sidebar.tabs.examples");
}

const char* ExamplesPanel::icon() const
{
    return icons::kLightbulb;
}

void ExamplesPanel::draw()
{
    const std::vector<docs::Example>* examples = m_ui.examples();
    if (!examples)
    {
        m_ui.drawMissing();
        return;
    }
    ImGui::SetNextItemWidth(-1);
    searchField("filter", m_query, tr("desktop.examples.filter"));
    ImGui::Dummy({0, px(2)});
    const std::string query = docs::folded(base::trim(m_query));
    const std::string shown = m_ui.shown();
    bool any = false;
    bool openMenu = false;
    ImGui::BeginChild("list", {0, 0}, ImGuiChildFlags_NavFlattened);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    for (const docs::Example& example : *examples)
    {
        if (!query.empty() && !docs::folded(example.title + " " + example.description + " " + example.id).contains(query))
            continue;
        any = true;
        const std::string missing = m_ui.missing(example);
        const RowEvents events = listRow(example.id.c_str(), example.title,
                                         {.icon = example.folder ? icons::kFolder : icons::kFileCode,
                                          .detail = example.description,
                                          .hint = missing.empty() ? std::string() : std::string(icons::kTriangleAlert),
                                          .selected = example.id == shown,
                                          .dim = !missing.empty()});
        if (!missing.empty() && ImGui::IsItemHovered())
            tooltip(tr("desktop.examples.missing", {{"features", missing}}));
        if (events.clicked)
            m_ui.open(example.id, events.doubleClicked);
        if (events.menu)
        {
            m_menuExample = example.id;
            openMenu = true;
        }
    }
    ImGui::PopStyleVar();
    if (!any)
        emptyNote(tr("examples.none"), icons::kLightbulb);
    if (openMenu)
        ImGui::OpenPopup("menu");
    if (ImGui::BeginPopup("menu"))
    {
        if (const docs::Example* example = m_ui.find(m_menuExample))
            m_ui.drawMenu(*example);
        ImGui::EndPopup();
    }
    ImGui::EndChild();
}

} // namespace b2op::ui
