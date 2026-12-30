#include "FileDocument.h"
#include "docs/DocsUi.h"
#include "editor/EditorOptions.h"
#include "ModeSwitch.h"
#include "ProjectPanels.h"
#include "projects/scene/ImageEditor.h"
#include "projects/remote/RemoteEditor.h"
#include "projects/scene/SceneEditor.h"
#include "projects/scene/SceneView.h"
#include "blocks/BlockCanvas.h"

#include "editor/Assist.h"
#include "editor/CodeEditor.h"
#include "editor/LanguageUi.h"

#include "base/Log.h"
#include "i18n/Translations.h"
#include "programs/Programs.h"
#include "project/Folder.h"
#include "project/Paths.h"
#include "scene/Codegen.h"
#include "scene/Model.h"
#include "settings/Schema.h"
#include "device/Board.h"
#include "device/DeviceManager.h"
#include "device/Session.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace b2op::ui
{

using i18n::tr;
using project::FileKind;
using project::OpenProject;
using project::ProjectFile;

namespace
{

std::string withoutCr(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
            continue;
        result += text[i];
    }
    return result;
}

std::string withCr(std::string_view text)
{
    std::string result;
    result.reserve(text.size() + text.size() / 32);
    for (const char c : text)
    {
        if (c == '\n')
            result += '\r';
        result += c;
    }
    return result;
}

std::string formatBytes(std::size_t bytes)
{
    if (bytes < 1024)
        return fmt::format("{} B", bytes);
    if (bytes < 1024 * 1024)
        return fmt::format("{:.1f} kB", static_cast<double>(bytes) / 1024);
    return fmt::format("{:.1f} MB", static_cast<double>(bytes) / (1024 * 1024));
}

} // namespace

std::string FileDocument::title() const
{
    std::string name = project::relBaseName(m_path);
    const project::Workbench& bench = m_ui.bench();
    if (bench.projects().size() > 1)
    {
        if (const OpenProject* open = bench.find(m_project))
            name += " · " + open->project().title;
    }
    return name;
}

const char* FileDocument::icon() const
{
    const OpenProject* open = m_ui.bench().find(m_project);
    const ProjectFile* file = open ? open->project().file(m_path) : nullptr;
    return kindIcon(file ? project::fileKindOf(open->project(), *file) : project::fileKindByName(m_path));
}

bool FileDocument::isModified() const
{
    const OpenProject* open = m_ui.bench().find(m_project);
    return open && !open->isReadOnly() && open->isFileDirty(m_path);
}

std::shared_ptr<undo::Scope> FileDocument::undoScope()
{
    return m_ui.bench().find(m_project) ? m_ui.bench().history(m_project, m_path) : nullptr;
}

void FileDocument::draw()
{
    const OpenProject* open = m_ui.bench().find(m_project);
    const ProjectFile* file = open ? open->project().file(m_path) : nullptr;
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
        m_ui.setActiveProject(m_project);
    if (!file)
    {
        emptyNote(tr("files.notFound"), icons::kFile);
        return;
    }
    if (file->binary)
        drawImage(*file);
    else if (project::isSceneFile(*file))
        drawScene(*open, *file);
    else if (project::isRemoteFile(file->path))
        drawRemote(*open, *file);
    else if (open->project().mode(*file) == project::FileMode::Blocks)
    {
        const project::SplitContent split = project::splitBlocksHeader(file->content);
        if (split.header.empty())
            drawText(*open, *file);
        else
            drawBlocks(*open, *file, split.header.substr(project::kBlocksHeaderPrefix.size()));
    }
    else
        drawText(*open, *file);
}

bool FileDocument::help()
{
    const OpenProject* open = m_ui.bench().find(m_project);
    const ProjectFile* file = open ? open->project().file(m_path) : nullptr;
    if (!file || file->binary)
        return false;
    DocsUi& docs = m_ui.docs();
    using docs::HelpTable;
    if (project::isSceneFile(*file) && !m_scenePython)
        docs.helpFor(&HelpTable::places, "scene", "guide:scenes");
    else if (project::isRemoteFile(file->path))
        docs.helpFor(&HelpTable::places, "remote", "guide:app-controls");
    else if (m_blocks && open->project().mode(*file) == project::FileMode::Blocks && !m_showPython &&
             !(m_pythonBeside && m_editor && m_editor->isFocused()))
    {
        // The selected block, else the open category, else blocks in general.
        const blocks::Block* block = m_blocks->selected();
        if (block)
            docs.helpFor(&HelpTable::blocks, block->type(), "guide:program-lifecycle");
        else if (!m_blocks->openCategory().empty())
            docs.helpFor(&HelpTable::categories, m_blocks->openCategory(), "guide:program-lifecycle");
        else
            docs.helpFor(&HelpTable::places, "blocks", "guide:program-lifecycle");
    }
    else if (m_assist)
        m_assist->showHelp();
    else
        return false;
    return true;
}

bool FileDocument::hasTabMenu() const
{
    const OpenProject* open = m_ui.bench().find(m_project);
    const ProjectFile* file = open ? open->project().file(m_path) : nullptr;
    return file && ModeSwitch::canSwitch(*file) && !open->isReadOnly();
}

void FileDocument::drawTabMenu()
{
    const OpenProject* open = m_ui.bench().find(m_project);
    const ProjectFile* file = open ? open->project().file(m_path) : nullptr;
    if (!file)
        return;
    const bool blocks = open->project().mode(*file) == project::FileMode::Blocks;
    const std::string label = std::string(blocks ? icons::kFileCode : icons::kBlocks) + "  " + tr(blocks ? "modeSwitch.toPython" : "modeSwitch.toBlocks");
    if (ImGui::MenuItem(label.c_str(), nullptr, false, !m_ui.switchingMode()))
        m_ui.switchFileMode(m_project, m_path);
}

// ── Blocks ───────────────────────────────────────────────────────────────────────────────

BlockCanvas::Environment FileDocument::blockEnvironment(const OpenProject& open) const
{
    BlockCanvas::Environment env;
    env.showAdvanced = m_ui.settings().get(settings::kShowAdvancedBlocks);
    env.toolboxScale = static_cast<float>(m_ui.settings().get(settings::kToolboxBlockScale));

    // src/device/projectBoard.ts effectiveBoard(): the file's own board, the project's, the
    // type of the connected hubs when there is only one, else the B2OP hub.
    std::vector<const device::BoardProfile*> connected;
    for (const auto& session : m_ui.devices().sessions())
        if (session->has(device::Part::Program))
            connected.push_back(&session->profile());
    const auto fileBoards = open.project().fileBoards();
    std::string model;
    std::string source;
    if (const auto own = fileBoards.find(m_path); own != fileBoards.end() && !own->second.empty())
    {
        model = own->second;
        source = "file";
    }
    else if (!open.project().board().empty())
    {
        model = open.project().board();
        source = "project";
    }
    else
    {
        std::vector<std::string> models;
        for (const device::BoardProfile* p : connected)
            if (std::ranges::find(models, p->model) == models.end())
                models.push_back(p->model);
        model = models.size() == 1 ? models[0] : std::string(device::kB2opHubModel);
        source = models.size() == 1 ? "connected" : "default";
    }
    // The freshest data of the model: a connected hub's, else what this program knows.
    const device::BoardProfile* profile = nullptr;
    for (const device::BoardProfile* p : connected)
        if (p->model == model)
            profile = p;
    if (!profile)
        for (const device::BoardProfile& p : device::builtInBoards())
            if (p.model == model)
                profile = &p;
    env.boardLabel = model;
    env.boardKnown = profile != nullptr;
    if (profile)
    {
        env.board = blocks::ToolboxBoard{model, profile->features, !profile->pins.empty()};
        for (const device::BoardPin& pin : profile->pins)
        {
            env.pins.emplace_back(pin.gpio, pin.label);
            if (pin.adc)
                env.analogPins.emplace_back(pin.gpio, pin.label);
        }
    }
    env.boardTag = source == "file" ? tr("board.fileTag") : source == "connected" || source == "default" ? std::string("auto") : std::string();
    const std::string sourceKey = source == "file" ? "board.sourceFile" : source == "project" ? "board.sourceProject"
                                  : source == "connected"                ? "board.sourceConnected"
                                                                         : "board.sourceDefault";
    env.boardTooltip = tr(sourceKey);
    if (!profile)
        env.boardTooltip += " " + tr("desktop.blocks.boardUnknown");
    env.boardTooltip += " " + tr("board.clickToChoose");
    const int project = m_project;
    ProjectUi& ui = m_ui;
    env.chooseBoard = [&ui, project] { showHubsDialog(ui, project); };

    // src/run/hubNames.ts: the project's hubs and the connected ones.
    for (const project::HubBinding& hub : open.project().hubs)
        if (!hub.name.empty())
            env.hubNames.push_back(hub.name);
    for (const auto& session : m_ui.devices().sessions())
        if (!session->name().empty())
            env.hubNames.push_back(session->name());
    std::ranges::sort(env.hubNames);
    env.hubNames.erase(std::unique(env.hubNames.begin(), env.hubNames.end()), env.hubNames.end());
    // The project's scenes (src/scene/registry.ts); "Create scene" stays in the blocks.
    env.scenes = m_ui.codegenContext(m_project).scenes;
    env.createScene = [this] { m_ui.newScene(m_project, "", false); };
    // The project's remote names (src/remote/registry.ts).
    env.remotes = m_ui.codegenContext(m_project).remotes;
    env.createRemoteName = [this] { m_ui.createRemoteName(m_project); };
    env.helpPage = [&ui](const std::string& type) { return ui.docs().blockPage(type); };
    env.showHelp = [&ui](const std::string& page) { ui.docs().help(page); };
    return env;
}

void FileDocument::drawBlocks(const OpenProject& open, const ProjectFile& file, std::string_view workspaceJson)
{
    if (!m_blocks)
        m_blocks = std::make_unique<BlockCanvas>(m_ui.bench().history(m_project, m_path));
    m_blocks->setEnvironment(blockEnvironment(open));
    // Loads again only when the file or the language changed.
    const blocks::CodegenContext& context = m_ui.codegenContext(m_project);
    m_blocks->show(workspaceJson, [&context](const std::string& name) -> std::string {
        for (const blocks::RemoteSymbol& s : context.remotes)
            if (s.role == "control" && s.name == name)
                return s.type == blocks::RemoteType::Bool ? "bool" : s.type == blocks::RemoteType::Str ? "text" : "number";
        return {};
    });
    writeBlocks(open, file);

    beginToolbar("blocksbar");
    if (iconButton("blocks", icons::kBlocks, tr("desktop.blocks.showBlocks"), {.active = !m_showPython}))
        m_showPython = false;
    ImGui::SameLine();
    if (iconButton("python", icons::kCode, tr("desktop.blocks.showPython"), {.active = m_showPython}))
        m_showPython = true;
    if (!m_showPython)
    {
        ImGui::SameLine();
        if (iconButton("beside", icons::kPanelRight, tr("desktop.blocks.pythonBeside"), {.active = m_pythonBeside}))
            m_pythonBeside = !m_pythonBeside;
        ImGui::SameLine();
        if (iconButton("toPython", icons::kFileCode, tr("modeSwitch.toPython"), {.enabled = !open.isReadOnly() && !m_ui.switchingMode()}))
            m_ui.switchFileMode(m_project, m_path);
        toolbarRight(BlockCanvas::zoomControlsWidth());
        m_blocks->drawZoomControls();
    }
    endToolbar();
    if (!m_codegenError.empty())
        warningBox(m_codegenError);
    if (m_showPython)
    {
        drawText(open, file);
        markBlockLines();
        return;
    }
    if (!m_blocks->error().empty())
    {
        emptyNote(m_blocks->error(), icons::kTriangleAlert);
        return;
    }
    if (!m_blocks->report().unknownTypes.empty())
    {
        std::vector<std::string> types = m_blocks->report().unknownTypes;
        std::ranges::sort(types);
        types.erase(std::unique(types.begin(), types.end()), types.end());
        std::string list;
        for (const std::string& type : types)
            list += (list.empty() ? "" : ", ") + type;
        warningBox(tr("desktop.blocks.unknownTypes", {{"types", list}}));
    }
    const std::string area(m_ui.settings().get(settings::kBlockArea));
    m_blocks->setWheelZooms(m_ui.settings().get(settings::kBlockWheel) == "zoom");
    if (!m_pythonBeside)
    {
        m_blocks->draw(area == "auto" ? isDark() : area == "dark");
        return;
    }
    // Blocks and their Python side by side, each in a child of fixed size (a table row took
    // its height from what the canvas drew and shrank); the divider between can be dragged.
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float divider = px(6);
    const float minSide = px(160);
    const float leftWidth = std::floor(std::clamp(avail.x * m_besideShare, std::min(minSide, avail.x / 2), std::max(avail.x - divider - minSide, avail.x / 2)));
    const float height = std::max(avail.y, px(40));
    if (ImGui::BeginChild("blocksside", {leftWidth, height}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        m_blocks->draw(area == "auto" ? isDark() : area == "dark");
    ImGui::EndChild();
    ImGui::SameLine(0, 0);
    ImGui::InvisibleButton("divider", {divider, height});
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (hot)
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive() && avail.x > 0)
        m_besideShare = std::clamp(m_besideShare + ImGui::GetIO().MouseDelta.x / avail.x, 0.15f, 0.85f);
    {
        const ImVec2 a = ImGui::GetItemRectMin();
        const ImVec2 b = ImGui::GetItemRectMax();
        const float x = std::floor((a.x + b.x) / 2);
        ImGui::GetWindowDrawList()->AddLine({x, a.y}, {x, b.y}, hot ? palette().accent : palette().border, hot ? px(2) : 1.0f);
    }
    ImGui::SameLine(0, 0);
    if (ImGui::BeginChild("pythonside", {0, height}))
    {
        m_besideBlocks = true;
        drawText(open, file);
        m_besideBlocks = false;
        markBlockLines();
    }
    ImGui::EndChild();
}

void FileDocument::writeBlocks(const OpenProject& open, const ProjectFile& file)
{
    blocks::Workspace* workspace = m_blocks->workspace();
    if (!workspace || open.isReadOnly() || m_blocks->isDragging())
        return;
    const blocks::CodegenContext& context = m_ui.codegenContext(m_project);
    const std::uint64_t revision = m_blocks->history().revision();
    if (revision == m_writtenRevision && m_blocks->loads() == m_writtenLoads && m_writtenContext == context)
        return;
    m_writtenRevision = revision;
    m_writtenLoads = m_blocks->loads();
    m_writtenContext = context;
    auto python = blocks::workspaceToPython(*workspace, context, true);
    if (!python)
    {
        m_codegenError = tr(python.error());
        base::log::warning("blocks: no Python for {}: {}", m_path, python.error().detail);
        return;
    }
    m_codegenError.clear();
    m_blockLines = std::move(python->lines);
    m_markedBlock = "\n";
    std::string content = programs::blocksContent(*workspace, python->code);
    const project::SplitContent split = project::splitBlocksHeader(content);
    std::string json(split.header.substr(project::kBlocksHeaderPrefix.size()));
    if (content != file.content)
        m_ui.bench().setContent(m_project, m_path, std::move(content));
    m_blocks->markSaved(std::move(json));
}

void FileDocument::markBlockLines()
{
    if (!m_editor || !m_blocks)
        return;
    // The selected block's own lines, or those of the statement it sits in.
    std::string id;
    for (const blocks::Block* b = m_blocks->selected(); b && id.empty(); b = b->parent())
        for (const blocks::BlockLines& l : m_blockLines)
            if (l.blockId == b->id())
                id = b->id();
    if (id == m_markedBlock)
        return;
    m_markedBlock = id;
    std::optional<std::pair<std::size_t, std::size_t>> lines;
    for (const blocks::BlockLines& l : m_blockLines)
        if (l.blockId == id)
            lines = std::pair{static_cast<std::size_t>(l.first), static_cast<std::size_t>(l.last)};
    m_editor->setLineMark(lines);
}

// ── Text ─────────────────────────────────────────────────────────────────────────────────

FileDocument::FileDocument(ProjectUi& ui, std::string id, int project, std::string path)
    : m_ui(ui), m_id(std::move(id)), m_project(project), m_path(std::move(path))
{
}

FileDocument::~FileDocument()
{
    m_assist.reset();
    if (m_editor)
        m_ui.language().removeEditor(m_editor.get());
}

std::filesystem::path FileDocument::diskPath() const
{
    return m_ui.language().pathOf(m_project, m_path);
}

std::string FileDocument::serverText() const
{
    const std::string text = m_editor ? m_editor->text() : m_synced;
    return m_prefix + (m_crlf ? withCr(text) : text);
}

void FileDocument::drawText(const OpenProject& open, const ProjectFile& file)
{
    const project::Project& p = open.project();
    // A header line holds the editor's own data: only the Python below it is shown, read-only,
    // until the block and scene editors exist.
    std::string_view shown = file.content;
    const char* noteKey = nullptr;
    if (project::isSceneFile(file))
    {
        shown = project::splitSceneHeader(file.content).body;
        noteKey = "desktop.editor.sceneReadOnly";
    }
    else if (p.mode(file) == project::FileMode::Blocks)
    {
        const project::SplitContent split = project::splitBlocksHeader(file.content);
        if (!split.header.empty())
        {
            shown = split.body;
            noteKey = "desktop.editor.blocksReadOnly";
        }
    }
    const bool readOnly = open.isReadOnly() || noteKey != nullptr;
    LanguageUi& language = m_ui.language();
    const bool python = project::foldCase(m_path).ends_with(".py");

    if (!m_editor)
    {
        m_editor = std::make_unique<CodeEditor>(m_ui.bench().history(m_project, m_path));
        m_editor->setOptions(editorOptions(m_ui.settings(), readOnly));
        m_editor->setPython(python);
        if (python)
        {
            m_assist = std::make_unique<EditorAssist>(language, *m_editor);
            language.ensureStarted();
        }
        m_editor->focus();
    }
    const CodeEditor::Options options = editorOptions(m_ui.settings(), readOnly);
    if (!(options == m_editor->options()))
        m_editor->setOptions(options);

    const unsigned switches = m_ui.bench().modeSwitches(m_project, m_path);
    if (open.revision() != m_revision || m_shownPath != m_path || m_textMode != p.mode(file) || m_textSwitches != switches)
    {
        // A switch between Python and blocks is a step of its own: the new text is not another.
        // Undone, it brings back the text that the editor's older steps fit.
        const bool switched = !m_shownPath.empty() && m_textSwitches != switches;
        const bool first = m_shownPath.empty() || switched || (m_textMode && *m_textMode != p.mode(file));
        m_textSwitches = switches;
        m_textMode = p.mode(file);
        if (m_shownPath != m_path)
        {
            language.addEditor(diskPath(), m_editor.get());
            if (m_assist)
                m_assist->setFile(diskPath(), [this] { return serverText(); });
        }
        m_revision = open.revision();
        m_shownPath = m_path;
        m_crlf = shown.find("\r\n") != std::string_view::npos;
        m_prefix = std::string(file.content.substr(0, static_cast<std::size_t>(shown.data() - file.content.data())));
        if (m_assist)
            m_assist->setHiddenLines(static_cast<std::size_t>(std::ranges::count(m_prefix, '\n')));
        std::string text = withoutCr(shown);
        if (text != m_synced || first)
        {
            if (first)
                m_editor->setText(text, switched);
            else if (text != m_editor->text())
                m_editor->updateText(text);
            m_synced = std::move(text);
            m_pushedRevision = m_editor->revision();
        }
    }
    if (m_assist)
        m_assist->setParameterHints(m_ui.settings().get(settings::kParameterHints));

    if (!noteKey && !m_besideBlocks && ModeSwitch::canSwitch(file) && p.mode(file) == project::FileMode::Python && !open.isReadOnly())
    {
        beginToolbar("pythonbar");
        if (iconButton("toBlocks", icons::kBlocks, tr("modeSwitch.toBlocks"), {.enabled = !m_ui.switchingMode()}))
            m_ui.switchFileMode(m_project, m_path);
        endToolbar();
    }
    if ((noteKey || open.isReadOnly()) && !m_besideBlocks)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(10), px(6)});
        ImGui::BeginChild("note", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
        ImGui::TextUnformatted(icons::kLock);
        ImGui::SameLine();
        ImGui::PopStyleColor();
        helpText(tr(noteKey ? noteKey : "desktop.editor.projectReadOnly"));
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }
    if (m_findOpen)
        drawFindBar();

    if (m_reveal)
    {
        m_editor->select(*m_reveal);
        m_editor->focus();
        m_reveal.reset();
    }
    if (m_assist)
        m_assist->beforeDraw();
    const float status = ImGui::GetFrameHeight();
    m_editor->draw("##code", {0, std::max(px(40), ImGui::GetContentRegionAvail().y - status)});
    if (m_editor->isFocused())
        language.setActiveFile(diskPath());
    if (m_editor->isFocused() || m_findBarFocused)
        handleKeys();
    if (m_assist)
        m_assist->afterDraw();

    // Changes go to the project, which saves them.
    if (m_editor->revision() != m_pushedRevision && !readOnly)
    {
        m_pushedRevision = m_editor->revision();
        std::string text = m_editor->text();
        if (text != m_synced)
        {
            m_ui.bench().setContent(m_project, m_path, m_prefix + (m_crlf ? withCr(text) : text));
            m_synced = std::move(text);
            if (const OpenProject* now = m_ui.bench().find(m_project))
                m_revision = now->revision();
        }
    }
    if (m_findOpen)
        updateMatches();

    // Ctrl and the wheel change the font size, if the settings say so.
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && io.MouseWheel != 0 && m_ui.settings().get(settings::kWheelZoom) &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
    {
        settings::Settings& s = m_ui.editableSettings();
        s.set(settings::kFontSize, std::clamp(s.get(settings::kFontSize) + (io.MouseWheel > 0 ? 1 : -1), 8.0, 32.0));
    }
    drawStatus();
}

void FileDocument::handleKeys()
{
    const auto pressed = [](ImGuiKeyChord chord) { return ImGui::IsKeyChordPressed(chord); };
    if (m_assist && m_editor->isFocused())
    {
        if (pressed(ImGuiKey_F12))
            m_assist->goToDefinition();
        else if (pressed(ImGuiMod_Shift | ImGuiKey_F12))
            m_assist->findReferences();
        else if (pressed(ImGuiKey_F2))
            m_assist->startRename();
        else if (pressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Space))
            m_assist->triggerParameterHints();
    }
    const bool readOnly = m_editor->options().readOnly;
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_F) || pressed(ImGuiMod_Ctrl | ImGuiKey_H))
    {
        m_findOpen = true;
        if (pressed(ImGuiMod_Ctrl | ImGuiKey_H))
            m_replaceOpen = true;
        m_replaceOpen = m_replaceOpen && !readOnly;
        m_findFocus = true;
        const lsp::Range selection = m_editor->selection();
        m_findAnchor = selection.start;
        if (selection.start.line == selection.end.line && selection.start != selection.end)
        {
            const std::string line = m_editor->line(selection.start.line);
            const std::size_t from = lsp::offsetOf(line, {0, selection.start.column});
            m_query.text = line.substr(from, lsp::offsetOf(line, {0, selection.end.column}) - from);
        }
    }
    if (!m_findOpen)
        return;
    if (pressed(ImGuiKey_F3) || pressed(ImGuiMod_Shift | ImGuiKey_F3))
        selectMatch(pressed(ImGuiKey_F3) ? 1 : -1);
    // The keys of VS Code's find widget.
    if (pressed(ImGuiMod_Alt | ImGuiKey_C))
        m_query.matchCase = !m_query.matchCase;
    if (pressed(ImGuiMod_Alt | ImGuiKey_W))
        m_query.wholeWord = !m_query.wholeWord;
    if (pressed(ImGuiMod_Alt | ImGuiKey_R))
        m_query.regex = !m_query.regex;
    if (m_replaceOpen && !readOnly)
    {
        if (pressed(ImGuiMod_Alt | ImGuiKey_P))
            m_query.preserveCase = !m_query.preserveCase;
        if (pressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_1))
            replaceOne();
        if (pressed(ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_Enter))
            replaceAll();
    }
    if (pressed(ImGuiKey_Escape))
        closeFind();
}

void FileDocument::closeFind()
{
    m_findOpen = false;
    m_findBarFocused = false;
    m_editor->setHighlights({});
    m_matchesRevision = ~0u;
    m_editor->focus();
}

std::optional<std::size_t> FileDocument::currentMatch() const
{
    const lsp::Range selection = m_editor->selection();
    const auto it = std::ranges::find_if(m_matches, [&](const SearchMatch& m) { return m.range == selection; });
    if (it == m_matches.end())
        return std::nullopt;
    return static_cast<std::size_t>(it - m_matches.begin());
}

void FileDocument::updateMatches()
{
    if (m_matchesRevision != m_editor->revision() || !(m_matchesQuery == m_query) ||
        m_matchesReplacement != m_replacement)
    {
        m_matchesRevision = m_editor->revision();
        m_matchesQuery = m_query;
        m_matchesReplacement = m_replacement;
        base::Result<std::vector<SearchMatch>> found = findMatches(m_editor->text(), m_query, m_replacement);
        m_findError = found ? std::string() : tr("desktop.search.badPattern");
        m_matches = found ? std::move(*found) : std::vector<SearchMatch>{};
        m_shownCurrent = currentMatch();
        showMatches();
        return;
    }
    // The selection moves with the keys and the mouse too.
    const std::optional<std::size_t> current = currentMatch();
    if (current != m_shownCurrent)
    {
        m_shownCurrent = current;
        showMatches();
    }
}

void FileDocument::showMatches()
{
    std::vector<lsp::Range> ranges;
    for (const SearchMatch& m : m_matches)
        ranges.push_back(m.range);
    m_editor->setHighlights(ranges, m_shownCurrent);
}

void FileDocument::selectMatch(int step)
{
    updateMatches();
    // The next one after the selection, or the one before.
    const lsp::Range selection = m_editor->selection();
    selectMatchFrom(step > 0 ? selection.end : selection.start, step);
}

void FileDocument::selectMatchFrom(lsp::Position at, int step)
{
    if (m_matches.empty())
        return;
    std::size_t index = m_matches.size() - 1;
    if (step >= 0)
    {
        const auto next = std::ranges::find_if(m_matches, [&](const SearchMatch& m) { return m.range.start >= at; });
        index = next == m_matches.end() ? 0 : static_cast<std::size_t>(next - m_matches.begin());
    }
    else
    {
        for (std::size_t i = m_matches.size(); i-- > 0;)
        {
            if (m_matches[i].range.start < at)
            {
                index = i;
                break;
            }
        }
    }
    m_editor->select(m_matches[index].range);
    m_shownCurrent = index;
    showMatches();
}

void FileDocument::replaceOne()
{
    updateMatches();
    const std::optional<std::size_t> current = currentMatch();
    if (!current)
    {
        selectMatch(1);
        return;
    }
    // Replacements of regular expressions are filled in for the match itself.
    const SearchMatch match = m_matches[*current];
    m_editor->applyEdits({{match.range, match.replacement}});
    // On to the next one after the new text, which may match too.
    lsp::Position after = match.range.start;
    const std::size_t newline = match.replacement.rfind('\n');
    if (newline == std::string::npos)
        after.column += lsp::codePointCount(match.replacement);
    else
    {
        after.line += static_cast<std::size_t>(std::ranges::count(match.replacement, '\n'));
        after.column = lsp::codePointCount(std::string_view(match.replacement).substr(newline + 1));
    }
    updateMatches();
    selectMatchFrom(after, 0);
}

void FileDocument::replaceAll()
{
    updateMatches();
    std::vector<lsp::TextEdit> edits;
    for (const SearchMatch& m : m_matches)
        edits.push_back({m.range, m.replacement});
    m_editor->applyEdits(std::move(edits));
    updateMatches();
}

void FileDocument::drawFindBar()
{
    const auto pressed = [](ImGuiKeyChord chord) { return ImGui::IsKeyChordPressed(chord); };
    // Before the field sees Escape, which would take its text back.
    if (m_findBarFocused && pressed(ImGuiKey_Escape))
    {
        closeFind();
        return;
    }
    const bool readOnly = m_editor->options().readOnly;
    bool focused = false;
    beginToolbar("find");
    if (iconButton("toggleReplace", m_replaceOpen ? icons::kChevronDown : icons::kChevronRight,
                   tr("desktop.search.toggleReplace"), {.enabled = !readOnly}))
        m_replaceOpen = !m_replaceOpen;
    ImGui::SameLine();
    if (m_findFocus)
    {
        ImGui::SetKeyboardFocusHere();
        m_findFocus = false;
    }
    ImGui::SetNextItemWidth(px(240));
    const bool enter = ImGui::InputTextWithHint("##find", tr("desktop.search.find").c_str(), &m_query.text,
                                                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (ImGui::IsItemEdited())
    {
        // Find as you type, from where the search began.
        updateMatches();
        selectMatchFrom(m_findAnchor, 0);
    }
    if (enter)
    {
        selectMatch(ImGui::GetIO().KeyShift ? -1 : 1);
        ImGui::SetKeyboardFocusHere(-1);
    }
    ImGui::SameLine();
    if (iconButton("case", "Aa", tr("desktop.search.matchCase") + " (Alt+C)", {.active = m_query.matchCase}))
        m_query.matchCase = !m_query.matchCase;
    ImGui::SameLine();
    if (iconButton("word", "W", tr("desktop.search.wholeWord") + " (Alt+W)", {.active = m_query.wholeWord}))
        m_query.wholeWord = !m_query.wholeWord;
    ImGui::SameLine();
    if (iconButton("regex", ".*", tr("desktop.search.regex") + " (Alt+R)", {.active = m_query.regex}))
        m_query.regex = !m_query.regex;
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    updateMatches();
    if (!m_findError.empty())
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette().danger), "%s", m_findError.c_str());
    else if (m_query.text.empty())
        ImGui::TextDisabled(" ");
    else if (m_matches.empty())
        ImGui::TextDisabled("%s", tr("desktop.search.noResults").c_str());
    else if (m_shownCurrent)
        ImGui::TextDisabled(
            "%s", tr("desktop.search.position", {{"index", *m_shownCurrent + 1}, {"total", m_matches.size()}}).c_str());
    else
        ImGui::TextDisabled("%s", tr("desktop.search.positionUnknown", {{"total", m_matches.size()}}).c_str());
    ImGui::SameLine();
    if (iconButton("previous", icons::kArrowUp, tr("desktop.search.previous"), {.enabled = !m_matches.empty()}))
        selectMatch(-1);
    ImGui::SameLine();
    if (iconButton("next", icons::kArrowDown, tr("desktop.search.next"), {.enabled = !m_matches.empty()}))
        selectMatch(1);
    ImGui::SameLine();
    const bool close = iconButton("close", icons::kX, tr("workspace.close") + " (Escape)");
    focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    endToolbar();
    if (m_replaceOpen && !readOnly)
    {
        beginToolbar("replace");
        ImGui::Dummy({iconButtonWidth(), 0});
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(240));
        if (ImGui::InputTextWithHint("##replace", tr("desktop.search.replace").c_str(), &m_replacement,
                                     ImGuiInputTextFlags_EnterReturnsTrue))
        {
            replaceOne();
            ImGui::SetKeyboardFocusHere(-1);
        }
        ImGui::SameLine();
        if (iconButton("preserveCase", "ABC", tr("desktop.search.preserveCase") + " (Alt+P)",
                       {.active = m_query.preserveCase}))
            m_query.preserveCase = !m_query.preserveCase;
        ImGui::SameLine();
        if (iconButton("one", icons::kReplace, tr("desktop.search.replaceOne") + " (Ctrl+Shift+1)",
                       {.enabled = !m_matches.empty()}))
            replaceOne();
        ImGui::SameLine();
        if (iconButton("all", icons::kReplaceAll, tr("desktop.search.replaceAll") + " (Ctrl+Alt+Enter)",
                       {.enabled = !m_matches.empty()}))
            replaceAll();
        focused = focused || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
        endToolbar();
    }
    m_findBarFocused = focused;
    if (close)
        closeFind();
}

void FileDocument::drawStatus()
{
    const lsp::Position cursor = m_editor->cursor();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {px(16), 0});
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(8));
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", tr("desktop.editor.position", {{"line", cursor.line + 1}, {"column", cursor.column + 1}}).c_str());
    ImGui::SameLine();
    const std::string indent = m_editor->insertsSpaces() ? tr("desktop.editor.spaces", {{"count", m_editor->tabSize()}})
                                                         : tr("desktop.editor.tabs", {{"count", m_editor->tabSize()}});
    ImGui::TextDisabled("%s", indent.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", m_crlf ? "CRLF" : "LF");
    if (m_assist)
    {
        LanguageUi& language = m_ui.language();
        const std::string text = language.statusText();
        const std::string label = std::string(language.statusIsProblem() ? icons::kInfo : icons::kCheck) + " " + text;
        const float width = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2 + px(8);
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right - width));
        ImGui::PushStyleColor(ImGuiCol_Text, language.statusIsProblem() ? palette().danger : palette().dimText);
        ImGui::PushStyleColor(ImGuiCol_Button, 0);
        if (ImGui::SmallButton((label + "###server").c_str()))
            ImGui::OpenPopup("server");
        ImGui::PopStyleColor(2);
        if (ImGui::BeginPopup("server"))
        {
            if (const auto& problem = language.service().problem())
            {
                ImGui::PushTextWrapPos(px(420));
                ImGui::TextUnformatted(tr(*problem).c_str());
                ImGui::PopTextWrapPos();
                ImGui::Separator();
            }
            if (ImGui::MenuItem(tr("desktop.commands.restartLanguageServer").c_str()))
                language.restart();
            ImGui::EndPopup();
        }
    }
    ImGui::PopStyleVar();
}

// ── Images ───────────────────────────────────────────────────────────────────────────────

// ── Remote controller layouts ────────────────────────────────────────────────────────────

void FileDocument::hidden()
{
    if (m_remoteEditor)
        m_remoteEditor->hidden();
}

void FileDocument::drawRemote(const OpenProject& open, const ProjectFile& file)
{
    if (!m_remoteEditor)
        m_remoteEditor = std::make_unique<RemoteEditor>(m_ui, m_id);
    beginToolbar("remotebar");
    m_remoteEditor->drawToolbar();
    ImGui::SameLine();
    toolbarRight(RemoteEditor::zoomControlsWidth());
    m_remoteEditor->drawZoomControls();
    endToolbar();
    m_remoteEditor->draw(open, file, m_path);
}

// ── Scenes ───────────────────────────────────────────────────────────────────────────────

void FileDocument::drawScene(const OpenProject& open, const ProjectFile& file)
{
    if (!m_scene)
        m_scene = std::make_unique<SceneView>();
    const project::Project& p = open.project();
    const project::SplitContent split = project::splitSceneHeader(file.content);
    const std::string_view header = split.header.substr(std::min(split.header.size(), project::kSceneHeaderPrefix.size()));
    const base::Result<scene::SceneDoc> parsed = scene::parseScene(header);
    // The Python in step with this version's generator (and the file's name), as the web app
    // keeps it: a file from an older version gets fixed Python.
    if (parsed && !open.isReadOnly() && open.revision() != m_sceneImagesRevision)
    {
        std::string want = scene::withSceneHeader(*parsed, scene::sceneToPython(*parsed, scene::moduleOfPath(m_path)));
        if (want != file.content)
        {
            m_ui.bench().setContent(m_project, m_path, std::move(want));
            return;
        }
    }
    // Editable unless the project is read-only; a broken header is shown read-only (with why).
    const bool editing = parsed && !open.isReadOnly();
    if (editing && !m_sceneEditor)
        m_sceneEditor = std::make_unique<SceneEditor>(m_ui, m_id);

    beginToolbar("scenebar");
    if (iconButton("scene", icons::kMonitor, tr("desktop.scene.showScene"), {.active = !m_scenePython}))
        m_scenePython = false;
    ImGui::SameLine();
    if (iconButton("python", icons::kCode, tr("desktop.scene.showPython"), {.active = m_scenePython}))
        m_scenePython = true;
    if (!m_scenePython && editing)
    {
        ImGui::SameLine();
        toolbarSeparator();
        ImGui::SameLine();
        m_sceneEditor->drawToolbar(open, file);
        ImGui::SameLine();
        toolbarRight(SceneView::zoomControlsWidth());
        m_sceneEditor->drawZoomControls();
    }
    else if (!m_scenePython && m_scene->doc())
    {
        ImGui::SameLine();
        toolbarRight(SceneView::zoomControlsWidth());
        m_scene->drawZoomControls();
    }
    endToolbar();
    if (m_scenePython)
    {
        drawText(open, file);
        return;
    }

    // The images it shows, by content: a changed picture builds the scene again.
    if (open.revision() != m_sceneImagesRevision)
    {
        m_sceneImagesRevision = open.revision();
        m_sceneImagesKey.clear();
        if (parsed)
            for (const scene::SceneWidget& w : parsed->widgets)
                if (w.kind() == "image")
                    if (const auto path = scene::resolveSceneSrc(m_path, w.text("src")))
                        if (const ProjectFile* image = p.file(*path))
                            m_sceneImagesKey += *path + "=" + project::contentHash(image->content) + "\n";
    }
    if (editing)
    {
        const SceneView& view = m_sceneEditor->view();
        std::vector<std::string> unknown;
        if (view.doc())
            for (const scene::SceneWidget& w : view.doc()->widgets)
                if (!scene::isKnownKind(w.kind()) && std::ranges::find(unknown, w.kind()) == unknown.end())
                    unknown.push_back(w.kind());
        if (!unknown.empty())
        {
            std::string kinds;
            for (const std::string& k : unknown)
                kinds += (kinds.empty() ? "" : ", ") + k;
            warningBox(tr("desktop.scene.unknownKinds", {{"kinds", kinds}}));
        }
        if (!view.problems().empty())
        {
            std::string text = tr("desktop.scene.hubTrouble");
            for (const base::Error& problem : view.problems())
                text += "\n• " + tr(problem);
            warningBox(text);
        }
        m_sceneEditor->draw(open, file, m_path);
        return;
    }
    m_scene->show(header, m_sceneImagesKey, [&p, this](const std::string& src) -> std::optional<std::vector<std::uint8_t>> {
        const auto path = scene::resolveSceneSrc(m_path, src);
        const ProjectFile* image = path ? p.file(*path) : nullptr;
        if (!image)
            return std::nullopt;
        return std::vector<std::uint8_t>(image->content.begin(), image->content.end());
    });
    if (!m_scene->error().empty())
    {
        emptyNote(m_scene->error(), icons::kTriangleAlert);
        return;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(10), px(6)});
    ImGui::BeginChild("note", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
    ImGui::TextUnformatted(icons::kLock);
    ImGui::SameLine();
    ImGui::PopStyleColor();
    helpText(tr("desktop.scene.viewOnly"));
    ImGui::EndChild();
    ImGui::PopStyleVar();

    std::vector<std::string> unknown;
    for (const scene::SceneWidget& w : m_scene->doc()->widgets)
        if (!scene::isKnownKind(w.kind()) && std::ranges::find(unknown, w.kind()) == unknown.end())
            unknown.push_back(w.kind());
    if (!unknown.empty())
    {
        std::string kinds;
        for (const std::string& k : unknown)
            kinds += (kinds.empty() ? "" : ", ") + k;
        warningBox(tr("desktop.scene.unknownKinds", {{"kinds", kinds}}));
    }
    if (!m_scene->problems().empty())
    {
        std::string text = tr("desktop.scene.hubTrouble");
        for (const base::Error& problem : m_scene->problems())
            text += "\n• " + tr(problem);
        warningBox(text);
    }
    m_scene->draw();
}

void FileDocument::drawImage(const ProjectFile& file)
{
    const std::string hash = project::contentHash(file.content);
    const bool webp = project::binaryTypeOf(file.path) == "image/webp";
    if (hash != m_imageHash)
    {
        m_imageHash = hash;
        m_image.reset();
        m_imageError.clear();
        if (!webp)
        {
            DecodedImage decoded = decodeImage(file.content);
            m_image = std::move(decoded.texture);
            m_imageError = std::move(decoded.error);
        }
    }

    if (!m_imageEditor)
        m_imageEditor = std::make_unique<ImageEditor>(m_ui);
    // Cropping: the controls instead of the toolbar, the original instead of the picture.
    if (m_imageEditor->isCropping())
    {
        beginToolbar("image");
        m_imageEditor->drawCropBar(m_project, m_path);
        endToolbar();
        if (m_imageEditor->isCropping())
            m_imageEditor->draw();
        return;
    }

    beginToolbar("image");
    if (m_image)
    {
        m_imageEditor->drawButtons(m_project, file);
        ImGui::SameLine();
    }
    std::string info = formatBytes(file.content.size());
    if (m_image)
        info = fmt::format("{} × {} · {}", m_image->width(), m_image->height(), info);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", info.c_str());
    if (m_image)
    {
        ImGui::SameLine();
        toolbarRight(iconButtonWidth() * 4 + px(60));
        if (iconButton("fit", icons::kMaximize2, tr("image.fit"), {.active = m_zoom == 0}))
            m_zoom = 0;
        ImGui::SameLine();
        if (iconButton("out", icons::kZoomOut, tr("desktop.commands.zoomOut")))
            m_zoom = std::max(0.05f, (m_zoom == 0 ? 1.0f : m_zoom) / 1.25f);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        const std::string percent = m_zoom == 0 ? tr("desktop.editor.fit") : fmt::format("{:.0f} %", m_zoom * 100);
        ImGui::SetNextItemWidth(px(50));
        ImGui::TextUnformatted(percent.c_str());
        ImGui::SameLine();
        if (iconButton("in", icons::kZoomIn, tr("desktop.commands.zoomIn")))
            m_zoom = std::min(32.0f, (m_zoom == 0 ? 1.0f : m_zoom) * 1.25f);
        ImGui::SameLine();
        if (iconButton("one", icons::kSearch, tr("desktop.commands.zoomReset"), {.active = m_zoom == 1}))
            m_zoom = 1;
    }
    endToolbar();

    if (webp || !m_image)
    {
        emptyNote(webp ? tr("desktop.editor.noPreview") : tr("desktop.editor.imageBroken", {{"error", m_imageError}}),
                  icons::kImage);
        return;
    }
    ImGui::BeginChild("picture", {0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float width = static_cast<float>(m_image->width());
    const float height = static_cast<float>(m_image->height());
    // Fit: as large as possible, but never larger than the image itself.
    const float zoom = m_zoom > 0 ? m_zoom : std::min({1.0f, (room.x - px(16)) / width, (room.y - px(16)) / height});
    const ImVec2 size{std::max(1.0f, std::floor(width * zoom)), std::max(1.0f, std::floor(height * zoom))};
    ImGui::SetCursorPos({std::max(px(8), std::floor((room.x - size.x) / 2)), std::max(px(8), std::floor((room.y - size.y) / 2))});
    // A checkerboard shows transparent parts.
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float cell = px(8);
    draw.PushClipRect(at, {at.x + size.x, at.y + size.y}, true);
    for (float y = 0; y < size.y; y += cell)
        for (float x = 0; x < size.x; x += cell)
        {
            const bool dark = (static_cast<int>(x / cell) + static_cast<int>(y / cell)) % 2 == 1;
            draw.AddRectFilled({at.x + x, at.y + y}, {at.x + x + cell, at.y + y + cell},
                               dark ? mix(palette().surface, palette().border, 0.5f) : palette().surface);
        }
    draw.PopClipRect();
    ImGui::Image(m_image->ref(), size);
    // Ctrl and the wheel zoom.
    if (ImGui::IsWindowHovered() && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0)
        m_zoom = std::clamp(zoom * (ImGui::GetIO().MouseWheel > 0 ? 1.25f : 0.8f), 0.05f, 32.0f);
    ImGui::EndChild();
}

} // namespace b2op::ui
