#include "ModeSwitch.h"

#include "FileDocument.h"
#include "ProjectUi.h"
#include "blocks/BlockCanvas.h"
#include "blocks/PythonToBlocks.h"
#include "project/Paths.h"

#include "base/Log.h"
#include "base/MainQueue.h"
#include "i18n/Translations.h"
#include "ui/Dialogs.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Notices.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <imgui.h>

#include <algorithm>

namespace b2op::ui
{

using i18n::tr;
using project::FileMode;

namespace
{

/// The web app's newBlocksProject().workspace.
blocks::Json emptyWorkspace()
{
    return blocks::Json::parse(R"({"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","x":40,"y":40},{"type":"program_forever","x":40,"y":160}]}})");
}

std::string withBlocksHeader(const blocks::Json& workspace, const std::string& python)
{
    return std::string(project::kBlocksHeaderPrefix) + workspace.dump(-1, ' ', false, blocks::Json::error_handler_t::replace) + "\n" + python;
}

std::vector<std::string> linesOf(std::string_view text)
{
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size())
    {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string_view::npos)
        {
            if (start < text.size())
                out.emplace_back(text.substr(start));
            break;
        }
        out.emplace_back(text.substr(start, nl - start));
        start = nl + 1;
    }
    return out;
}

/// One row of a side-by-side comparison: a line on the left, on the right, or both.
struct DiffRow
{
    std::optional<std::size_t> left;
    std::optional<std::size_t> right;
};

/// Lines side by side, aligned by their longest common sequence.
std::vector<DiffRow> diffLines(const std::vector<std::string>& a, const std::vector<std::string>& b)
{
    // Common start and end first: most switches change little.
    std::size_t head = 0;
    while (head < a.size() && head < b.size() && a[head] == b[head])
        ++head;
    std::size_t tail = 0;
    while (tail < a.size() - head && tail < b.size() - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail])
        ++tail;
    const std::size_t n = a.size() - head - tail;
    const std::size_t m = b.size() - head - tail;
    std::vector<DiffRow> rows;
    for (std::size_t i = 0; i < head; ++i)
        rows.push_back({i, i});
    if (n * m > 4'000'000)
    {
        // Too long to align: one block of removed lines, one of added ones.
        for (std::size_t i = 0; i < n; ++i)
            rows.push_back({head + i, std::nullopt});
        for (std::size_t j = 0; j < m; ++j)
            rows.push_back({std::nullopt, head + j});
    }
    else
    {
        std::vector<std::vector<unsigned>> lcs(n + 1, std::vector<unsigned>(m + 1, 0));
        for (std::size_t i = n; i-- > 0;)
            for (std::size_t j = m; j-- > 0;)
                lcs[i][j] = a[head + i] == b[head + j] ? lcs[i + 1][j + 1] + 1 : std::max(lcs[i + 1][j], lcs[i][j + 1]);
        std::size_t i = 0;
        std::size_t j = 0;
        while (i < n || j < m)
        {
            if (i < n && j < m && a[head + i] == b[head + j])
            {
                rows.push_back({head + i++, head + j++});
                continue;
            }
            // Pair a removed line with an added one where both change.
            const bool removed = i < n && (j >= m || lcs[i + 1][j] >= lcs[i][j + 1]);
            const bool added = j < m && (i >= n || lcs[i][j + 1] >= lcs[i + 1][j]);
            if (removed && added)
                rows.push_back({head + i++, head + j++});
            else if (removed)
                rows.push_back({head + i++, std::nullopt});
            else
                rows.push_back({std::nullopt, head + j++});
        }
    }
    for (std::size_t k = 0; k < tail; ++k)
        rows.push_back({a.size() - tail + k, b.size() - tail + k});
    return rows;
}

/// Code of the raw Python blocks of workspace JSON.
void rawPieces(const blocks::Json& node, std::vector<std::string>& out)
{
    if (node.is_object())
    {
        if (node.contains("type") && node["type"] == "raw_python" && node.contains("data") && node["data"].is_string())
            out.push_back(node["data"].get<std::string>());
        if (node.contains("type") && node["type"] == "raw_python_expr" && node.contains("fields") && node["fields"].contains("CODE"))
            out.push_back(node["fields"]["CODE"].get<std::string>());
        for (const auto& [key, value] : node.items())
            rawPieces(value, out);
    }
    else if (node.is_array())
        for (const blocks::Json& v : node)
            rawPieces(v, out);
}

/// Python side by side: what the file holds now and what it would hold.
class Comparison
{
  public:
    Comparison(std::string leftTitle, const std::string& left, std::string rightTitle, const std::string& right)
        : m_leftTitle(std::move(leftTitle)), m_rightTitle(std::move(rightTitle)), m_left(linesOf(left)), m_right(linesOf(right)), m_rows(diffLines(m_left, m_right))
    {
        for (const DiffRow& r : m_rows)
            if (!r.left || !r.right || m_left[*r.left] != m_right[*r.right])
                ++m_changed;
    }

    void draw(float height) const
    {
        const Palette& p = palette();
        if (m_changed == 0)
            helpText(tr("desktop.modeSwitch.noDifferences"));
        else
            helpText(tr("desktop.modeSwitch.differences", {{"count", m_changed}}));
        constexpr ImGuiTableFlags flags = ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                          ImGuiTableFlags_SizingStretchSame;
        if (!ImGui::BeginTable("compare", 2, flags, {0, height}))
            return;
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(m_leftTitle.c_str());
        ImGui::TableSetupColumn(m_rightTitle.c_str());
        ImGui::TableHeadersRow();
        ImGui::PushFont(fonts().code, kSmallTextSize - 1);
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(m_rows.size()));
        while (clipper.Step())
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
            {
                const DiffRow& r = m_rows[static_cast<std::size_t>(row)];
                const bool same = r.left && r.right && m_left[*r.left] == m_right[*r.right];
                ImGui::TableNextRow();
                for (int side = 0; side < 2; ++side)
                {
                    ImGui::TableSetColumnIndex(side);
                    const std::optional<std::size_t> line = side == 0 ? r.left : r.right;
                    if (!same)
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, line ? withAlpha(side == 0 ? p.danger : p.okText, 0.18f) : withAlpha(p.dimText, 0.08f));
                    if (!line)
                        continue;
                    const std::string& text = (side == 0 ? m_left : m_right)[*line];
                    ImGui::PushStyleColor(ImGuiCol_Text, same ? p.dimText : p.text);
                    ImGui::TextUnformatted(text.empty() ? " " : text.c_str());
                    ImGui::PopStyleColor();
                }
            }
        ImGui::PopFont();
        ImGui::EndTable();
    }

  private:
    std::string m_leftTitle;
    std::string m_rightTitle;
    std::vector<std::string> m_left;
    std::vector<std::string> m_right;
    std::vector<DiffRow> m_rows;
    int m_changed = 0;
};

void callout(const std::string& text, bool ok)
{
    const Palette& p = palette();
    if (!ok)
    {
        warningBox(text);
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, p.okText);
    ImGui::TextUnformatted(icons::kCheck);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    richText(text);
}

void rawList(const std::vector<std::string>& pieces)
{
    if (pieces.empty())
        return;
    sectionTitle(tr("desktop.modeSwitch.rawPieces"));
    ImGui::PushFont(fonts().code, kSmallTextSize - 1);
    ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
    for (std::size_t i = 0; i < pieces.size() && i < 8; ++i)
    {
        std::string first = pieces[i].substr(0, pieces[i].find('\n'));
        if (first.size() < pieces[i].size())
            first += " …";
        ImGui::TextUnformatted(first.c_str());
    }
    if (pieces.size() > 8)
        ImGui::TextUnformatted("…");
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

} // namespace

struct ModeSwitch::Result
{
    FileMode from = FileMode::Python;
    std::string body;
    /// Python → blocks: the blocks of the header, if any, and their Python.
    std::optional<blocks::Json> saved;
    std::string savedPython;
    bool pythonEdited = false;
    blocks::TranslationCheck check;
};

ModeSwitch::ModeSwitch(ProjectUi& ui) : m_ui(ui) {}

ModeSwitch::~ModeSwitch() = default;

bool ModeSwitch::canSwitch(const project::ProjectFile& file)
{
    return !file.binary && project::foldCase(file.path).ends_with(".py") && !project::isSceneFile(file);
}

void ModeSwitch::start(int project, const std::string& path)
{
    const project::OpenProject* open = m_ui.bench().find(project);
    const project::ProjectFile* file = open ? open->project().file(path) : nullptr;
    if (m_busy || !file || !canSwitch(*file) || open->isReadOnly())
        return;
    m_ui.openFile(project, path);
    m_busy = true;
    const FileMode from = open->project().mode(*file);
    std::string content = file->content;
    const blocks::CodegenContext context = m_ui.codegenContext(project);
    const auto library = blockLibrary(nullptr, "en");
    if (!library)
    {
        m_busy = false;
        return;
    }
    m_progress = m_ui.notices().startProgress(tr("desktop.modeSwitch.working"));
    std::weak_ptr<ModeSwitch*> self = m_self;
    base::MainQueue& queue = m_ui.queue();
    m_worker.post([self, &queue, project, path, from, content, context, library]() mutable {
        auto result = std::make_shared<Result>();
        result->from = from;
        const project::SplitContent split = project::splitBlocksHeader(content);
        result->body = std::string(split.body);
        try
        {
            if (from == FileMode::Python && !split.header.empty())
            {
                result->saved = blocks::Json::parse(split.header.substr(project::kBlocksHeaderPrefix.size()));
                result->savedPython = blocks::pythonOfWorkspace(*result->saved, context, library).value_or("");
                result->pythonEdited = !blocks::samePython(result->savedPython, result->body);
            }
            result->check = blocks::checkTranslation(result->body, context, library);
        }
        catch (const std::exception& e)
        {
            base::log::warning("mode switch: {}", e.what());
        }
        queue.post([self, project, path, content = std::move(content), result]() mutable {
            if (const auto alive = self.lock())
                (*alive)->finished(project, path, std::move(content), result);
        });
    });
}

void ModeSwitch::finished(int project, const std::string& path, std::string content, std::shared_ptr<Result> result)
{
    m_busy = false;
    m_progress.reset();
    const project::OpenProject* open = m_ui.bench().find(project);
    const project::ProjectFile* file = open ? open->project().file(path) : nullptr;
    // The file changed meanwhile: what was checked no longer holds.
    if (!file || file->content != content)
        return;
    ProjectUi& ui = m_ui;
    const auto apply = [&ui, project, path](FileMode mode, std::string newContent) { ui.bench().switchMode(project, path, mode, std::move(newContent)); };
    const blocks::TranslationCheck& check = result->check;
    std::vector<std::string> raws;
    if (check.hasRaw)
        rawPieces(check.workspace, raws);

    if (result->from == FileMode::Blocks)
    {
        // The header stays, so the blocks can come back.
        if (!check.hasRaw && check.roundTripOk)
        {
            apply(FileMode::Python, content);
            return;
        }
        auto comparison = std::make_shared<Comparison>(tr("desktop.modeSwitch.pythonNow"), result->body, tr("desktop.modeSwitch.pythonBack"), check.regen);
        ui.dialogs().custom(tr("modeSwitch.toPythonTitle"), 920, [=, &ui]() {
            richText(tr("modeSwitch.lossyIntro"));
            if (check.hasRaw)
                richText("• " + tr("modeSwitch.lossyRaw"));
            if (!check.roundTripOk)
                richText("• " + tr("modeSwitch.lossyRoundTrip"));
            helpText(tr("modeSwitch.savedBlocksKept"));
            ImGui::Dummy({0, px(4)});
            comparison->draw(px(320));
            rawList(raws);
            ImGui::Dummy({0, px(6)});
            // Enter answers with the usual choice (before a focused button could take it).
            const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false);
            if (!enter && button(tr("common.cancel")))
                return false;
            ImGui::SameLine();
            if (button(tr("modeSwitch.switchAnyway"), {.kind = ButtonKind::Primary}) || enter)
            {
                ui.bench().switchMode(project, path, FileMode::Python, content);
                return false;
            }
            return true;
        });
        return;
    }

    const auto confirmDiscard = [&ui, project, path] {
        ui.dialogs().confirm({tr("modeSwitch.discardTitle"), tr("modeSwitch.discardBody"), tr("modeSwitch.discard"), true}, [&ui, project, path](bool yes) {
            if (yes)
                ui.bench().switchMode(project, path, FileMode::Blocks, withBlocksHeader(emptyWorkspace(), ""));
        });
    };

    if (!result->saved)
    {
        if (!check.hasRaw && check.roundTripOk)
        {
            apply(FileMode::Blocks, withBlocksHeader(check.workspace, check.regen));
            return;
        }
        auto comparison = std::make_shared<Comparison>(tr("desktop.modeSwitch.pythonNow"), result->body, tr("desktop.modeSwitch.pythonOfBlocks"), check.regen);
        ui.dialogs().custom(tr("modeSwitch.toBlocksTitle"), 920, [=, &ui]() {
            richText(tr("modeSwitch.notFullyTranslatable"));
            if (check.hasRaw)
                callout(tr("modeSwitch.rawStays"), false);
            if (!check.roundTripOk)
                callout(tr("modeSwitch.roundTripFailed"), false);
            richText("• " + tr("modeSwitch.bestEffortExplain"));
            richText("• " + tr("modeSwitch.discardExplain"));
            ImGui::Dummy({0, px(4)});
            comparison->draw(px(320));
            rawList(raws);
            ImGui::Dummy({0, px(6)});
            const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false);
            if (!enter && button(tr("common.cancel")))
                return false;
            ImGui::SameLine();
            if (!enter && button(tr("modeSwitch.discard"), {.kind = ButtonKind::Danger}))
            {
                confirmDiscard();
                return false;
            }
            ImGui::SameLine();
            if (button(tr("modeSwitch.bestEffort"), {.kind = ButtonKind::Primary}) || enter)
            {
                ui.bench().switchMode(project, path, FileMode::Blocks, withBlocksHeader(check.workspace, check.regen));
                return false;
            }
            return true;
        });
        return;
    }

    // Saved blocks in the file: load them, or make new ones from the Python.
    if (!result->pythonEdited && check.roundTripOk)
    {
        apply(FileMode::Blocks, withBlocksHeader(*result->saved, result->savedPython));
        return;
    }
    auto savedComparison = std::make_shared<Comparison>(tr("desktop.modeSwitch.pythonNow"), result->body, tr("desktop.modeSwitch.pythonOfSaved"), result->savedPython);
    auto newComparison = std::make_shared<Comparison>(tr("desktop.modeSwitch.pythonNow"), result->body, tr("desktop.modeSwitch.pythonOfBlocks"), check.regen);
    auto showSaved = std::make_shared<bool>(true);
    const blocks::Json saved = *result->saved;
    const std::string savedPython = result->savedPython;
    const bool pythonEdited = result->pythonEdited;
    ui.dialogs().custom(tr("modeSwitch.toBlocks"), 920, [=, &ui]() {
        richText(tr("modeSwitch.hasSavedBlocks"));
        ImGui::Dummy({0, px(4)});
        ImGui::PushFont(fonts().bold, 0);
        ImGui::TextUnformatted(tr("modeSwitch.loadSaved").c_str());
        ImGui::PopFont();
        callout(tr(pythonEdited ? "modeSwitch.pythonEdited" : "modeSwitch.savedMatches"), !pythonEdited);
        ImGui::PushFont(fonts().bold, 0);
        ImGui::TextUnformatted(tr("modeSwitch.generateHeading").c_str());
        ImGui::PopFont();
        if (check.hasRaw)
            callout(tr("modeSwitch.rawStays"), false);
        if (!check.roundTripOk)
            callout(tr("modeSwitch.roundTripMismatch"), false);
        if (!check.hasRaw && check.roundTripOk)
            callout(tr("modeSwitch.translatesCleanly"), true);
        ImGui::PushFont(fonts().bold, 0);
        ImGui::TextUnformatted(tr("modeSwitch.discard").c_str());
        ImGui::PopFont();
        helpText(tr("modeSwitch.discardAllExplain"));
        ImGui::Dummy({0, px(4)});
        // Which of the two the comparison shows.
        if (ImGui::RadioButton(tr("desktop.modeSwitch.compareSaved").c_str(), *showSaved))
            *showSaved = true;
        ImGui::SameLine();
        if (ImGui::RadioButton(tr("desktop.modeSwitch.compareNew").c_str(), !*showSaved))
            *showSaved = false;
        (*showSaved ? savedComparison : newComparison)->draw(px(280));
        if (!*showSaved)
            rawList(raws);
        ImGui::Dummy({0, px(6)});
        const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false);
        if (!enter && button(tr("common.cancel")))
            return false;
        ImGui::SameLine();
        if (!enter && button(tr("modeSwitch.discard"), {.kind = ButtonKind::Danger}))
        {
            confirmDiscard();
            return false;
        }
        ImGui::SameLine();
        if (!enter && button(tr("modeSwitch.generate")))
        {
            ui.bench().switchMode(project, path, FileMode::Blocks, withBlocksHeader(check.workspace, check.regen));
            return false;
        }
        ImGui::SameLine();
        if (button(tr("modeSwitch.loadSaved"), {.kind = ButtonKind::Primary}) || enter)
        {
            ui.bench().switchMode(project, path, FileMode::Blocks, withBlocksHeader(saved, savedPython));
            return false;
        }
        return true;
    });
}

} // namespace b2op::ui
