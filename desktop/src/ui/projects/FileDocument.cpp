#include "FileDocument.h"

#include "i18n/Translations.h"
#include "project/Folder.h"
#include "project/Paths.h"
#include "settings/Schema.h"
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

/// Offset in the text on disk → offset in the text without "\r".
int shownOffset(std::string_view disk, std::size_t offset)
{
    offset = std::min(offset, disk.size());
    int crs = 0;
    for (std::size_t i = 0; i < offset; ++i)
    {
        if (disk[i] == '\r' && i + 1 < disk.size() && disk[i + 1] == '\n')
            ++crs;
    }
    return static_cast<int>(offset) - crs;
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
    else
        drawText(*open, *file);
}

// ── Text ─────────────────────────────────────────────────────────────────────────────────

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

    if (open.revision() != m_revision || m_shownPath != m_path || m_buffer.empty() != shown.empty())
    {
        m_revision = open.revision();
        m_shownPath = m_path;
        m_crlf = shown.find("\r\n") != std::string_view::npos;
        std::string text = withoutCr(shown);
        if (text != m_buffer)
        {
            m_buffer = std::move(text);
            m_reload = true;
        }
    }

    if (noteKey || open.isReadOnly())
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

    const settings::Settings& s = m_ui.settings();
    m_tabSize = static_cast<int>(s.get(settings::kTabSize));
    ImGui::PushFont(fonts().code, static_cast<float>(s.get(settings::kFontSize)) * scale());
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(10), px(8)});
    ImGui::PushStyleColor(ImGuiCol_FrameBg, palette().surface);
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_NoUndoRedo |
                                ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackCharFilter;
    if (readOnly)
        flags |= ImGuiInputTextFlags_ReadOnly;
    // ImGui takes Escape as "cancel" and would put back the text from before the click.
    const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape);
    const std::string before = escape ? m_buffer : std::string();
    const bool changed =
        ImGui::InputTextMultiline("##text", &m_buffer, ImGui::GetContentRegionAvail(), flags, &callback, this);
    if (escape && m_buffer != before)
    {
        m_buffer = before;
        m_reload = true;
    }
    const bool active = ImGui::IsItemActive();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImGui::PopFont();

    if (changed && !readOnly && !escape)
    {
        m_ui.bench().setText(m_project, m_path, m_crlf ? withCr(m_buffer) : m_buffer, true);
        m_revision = open.revision();
    }
    if (active && !readOnly)
    {
        // Our own undo: it belongs to the document, not to the field.
        const ImGuiKeyChord ctrl = ImGuiMod_Ctrl;
        if (ImGui::IsKeyChordPressed(ctrl | ImGuiKey_Z))
            undoOrRedo(false);
        else if (ImGui::IsKeyChordPressed(ctrl | ImGuiKey_Y) || ImGui::IsKeyChordPressed(ctrl | ImGuiMod_Shift | ImGuiKey_Z))
            undoOrRedo(true);
    }
    if (!active)
        m_reload = false; // an inactive field shows the buffer as it is
}

void FileDocument::undoOrRedo(bool redo)
{
    project::Workbench& bench = m_ui.bench();
    const std::optional<std::size_t> cursor = redo ? bench.redo(m_project, m_path) : bench.undo(m_project, m_path);
    const OpenProject* open = bench.find(m_project);
    const ProjectFile* file = open ? open->project().file(m_path) : nullptr;
    if (!cursor || !file)
        return;
    m_buffer = withoutCr(file->content);
    m_revision = open->revision();
    m_reload = true;
    m_cursor = shownOffset(file->content, *cursor);
}

int FileDocument::callback(ImGuiInputTextCallbackData* data)
{
    auto* self = static_cast<FileDocument*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter)
    {
        if (data->EventChar == '\t' && self->m_ui.settings().get(settings::kInsertSpaces))
        {
            data->EventChar = ' ';
            self->m_extraSpaces = std::max(0, self->m_tabSize - 1);
        }
        return 0;
    }
    if (self->m_reload)
    {
        self->m_reload = false;
        const std::string text = self->m_buffer; // the field may resize the buffer meanwhile
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, text.c_str(), text.c_str() + text.size());
        const int cursor = std::clamp(self->m_cursor.value_or(data->CursorPos), 0, data->BufTextLen);
        data->CursorPos = data->SelectionStart = data->SelectionEnd = cursor;
        self->m_cursor.reset();
    }
    if (self->m_extraSpaces > 0)
    {
        const std::string spaces(static_cast<std::size_t>(self->m_extraSpaces), ' ');
        self->m_extraSpaces = 0;
        data->InsertChars(data->CursorPos, spaces.c_str());
    }
    return 0;
}

// ── Images ───────────────────────────────────────────────────────────────────────────────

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

    beginToolbar("image");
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
