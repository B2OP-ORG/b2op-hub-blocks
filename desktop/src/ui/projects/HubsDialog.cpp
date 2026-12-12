#include "ProjectPanels.h"

#include "device/Board.h"
#include "i18n/Translations.h"
#include "project/Paths.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"

#include <imgui_internal.h>

#include <algorithm>
#include <set>

namespace b2op::ui
{

using i18n::tr;

namespace
{

constexpr std::string_view kNone = "\x01none";

/// Known boards, plus those named in the project that this program does not know.
std::vector<Option> boardOptions(const project::Project& p, const std::string& emptyLabel)
{
    static std::vector<std::string> values; // the options point into it
    values.clear();
    for (const device::BoardProfile& board : device::builtInBoards())
        values.push_back(board.model);
    std::vector<std::string> named{p.board()};
    for (const auto& [file, board] : p.fileBoards())
        named.push_back(board);
    for (const std::string& board : named)
    {
        if (!board.empty() && std::ranges::find(values, board) == values.end())
            values.push_back(board);
    }
    std::vector<Option> options{{"", emptyLabel}};
    const std::span<const device::BoardProfile> known = device::builtInBoards();
    for (const std::string& value : values)
    {
        const bool isKnown = std::ranges::any_of(known, [&](const device::BoardProfile& b) { return b.model == value; });
        options.push_back({value, isKnown ? value : tr("hubsDialog.unknownBoard", {{"board", value}})});
    }
    return options;
}

} // namespace

void showHubsDialog(ProjectUi& ui, int projectId)
{
    const project::OpenProject* open = ui.bench().find(projectId);
    if (!open)
        return;
    ui.dialogs().custom(
        tr("hubsDialog.heading", {{"project", open->project().title}}), 640, [&ui, projectId] {
            project::Workbench& bench = ui.bench();
            const project::OpenProject* now = bench.find(projectId);
            if (!now)
                return false;
            const project::Project& p = now->project();
            const bool writable = !now->isReadOnly();
            device::DeviceManager& devices = ui.devices();

            helpText(tr(p.hubs.empty() ? "hubsDialog.hubsNoteEmpty" : "hubsDialog.hubsNote"));
            ImGui::Dummy({0, px(6)});

            // Files a hub can run.
            std::vector<std::string> entries;
            for (const project::ProjectFile& file : p.files)
            {
                if (!file.binary && project::foldCase(file.path).ends_with(".py") && !project::isSceneFile(file))
                    entries.push_back(file.path);
            }
            // Bound hubs first, then connected ones not in the project yet.
            std::vector<std::string> chips;
            for (const project::HubBinding& binding : p.hubs)
                chips.push_back(binding.chipId);
            for (const run::Runnable& hub : ui.runner().runnable())
            {
                if (!hub.chipId.empty() && std::ranges::find(chips, hub.chipId) == chips.end())
                    chips.push_back(hub.chipId);
            }
            if (!chips.empty() &&
                ImGui::BeginTable("hubs", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX))
            {
                ImGui::TableSetupColumn(tr("hubsDialog.colHub").c_str(), ImGuiTableColumnFlags_WidthStretch, 1.0f);
                ImGui::TableSetupColumn(tr("hubsDialog.colRuns").c_str(), ImGuiTableColumnFlags_WidthStretch, 1.3f);
                ImGui::TableSetupColumn(tr("hubsDialog.colStatus").c_str(), ImGuiTableColumnFlags_WidthFixed);
                ImGui::TableSetupColumn("##remove", ImGuiTableColumnFlags_WidthFixed);
                ImGui::TableHeadersRow();
                for (const std::string& chip : chips)
                {
                    ImGui::PushID(chip.c_str());
                    const project::HubBinding* binding = p.binding(chip);
                    const std::string key = device::DeviceManager::keyOfChip(chip);
                    const device::Session* session = devices.find(key);
                    const std::string name = session ? devices.label(key)
                                             : binding && !binding->name.empty() ? binding->name
                                                                                 : chip;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(name.c_str());
                    tooltip(chip);

                    ImGui::TableNextColumn();
                    std::vector<Option> options{{kNone, tr("hubsDialog.notInProject")}};
                    const bool missing = binding && std::ranges::find(entries, binding->entry) == entries.end();
                    if (missing)
                        options.push_back({binding->entry, tr("hubs.missingFile", {{"file", binding->entry}})});
                    for (const std::string& entry : entries)
                        options.push_back({entry, entry});
                    std::string value = binding ? binding->entry : std::string(kNone);
                    ImGui::SetNextItemWidth(-1);
                    ImGui::BeginDisabled(!writable);
                    if (selectField("##runs", value, options))
                    {
                        const std::optional<std::string> entry =
                            value == kNone ? std::nullopt : std::optional<std::string>(value);
                        bench.change(projectId, [&](project::Project& q) {
                            q.bind(chip, entry, session ? session->name() : std::string());
                            return project::Outcome{};
                        });
                    }
                    ImGui::EndDisabled();

                    ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding();
                    ImGui::PushStyleColor(ImGuiCol_Text, session ? palette().text : palette().dimText);
                    ImGui::TextUnformatted(tr(session ? "hubsDialog.connected" : "hubsDialog.notConnected").c_str());
                    ImGui::PopStyleColor();

                    ImGui::TableNextColumn();
                    if (binding && writable &&
                        iconButton("remove", icons::kTrash2, tr("hubsDialog.removeHub", {{"hub", name}})))
                        bench.change(projectId, [&](project::Project& q) {
                            q.bind(chip, std::nullopt);
                            return project::Outcome{};
                        });
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }

            ImGui::Dummy({0, px(10)});
            std::string board = p.board();
            const std::vector<Option> boards = boardOptions(p, tr("hubsDialog.boardAuto"));
            ImGui::BeginDisabled(!writable);
            if (selectField(tr("hubsDialog.board").c_str(), board, boards))
                bench.change(projectId, [&](project::Project& q) {
                    q.setBoard(board);
                    return project::Outcome{};
                });
            ImGui::EndDisabled();
            helpText(tr("hubsDialog.boardNote"));

            std::vector<std::string> files = entries;
            for (const auto& [file, fileBoard] : p.fileBoards())
            {
                if (std::ranges::find(files, file) == files.end())
                    files.push_back(file);
            }
            if (files.size() > 1)
            {
                ImGui::Dummy({0, px(10)});
                sectionTitle(tr("hubsDialog.fileBoards"));
                helpText(tr("hubsDialog.fileBoardsNote"));
                ImGui::Dummy({0, px(4)});
                const std::vector<Option> perFile = boardOptions(p, tr("hubsDialog.projectBoard"));
                const std::map<std::string, std::string> fileBoards = p.fileBoards();
                if (ImGui::BeginTable("files", 2, ImGuiTableFlags_SizingStretchProp))
                {
                    for (const std::string& file : files)
                    {
                        ImGui::PushID(file.c_str());
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(file.c_str());
                        ImGui::TableNextColumn();
                        const auto found = fileBoards.find(file);
                        std::string value = found == fileBoards.end() ? std::string() : found->second;
                        ImGui::SetNextItemWidth(-1);
                        ImGui::BeginDisabled(!writable);
                        if (selectField("##board", value, perFile))
                            bench.change(projectId, [&](project::Project& q) {
                                q.setFileBoard(file, value);
                                return project::Outcome{};
                            });
                        ImGui::EndDisabled();
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
            }

            ImGui::Dummy({0, px(8)});
            const std::string done = tr("common.done");
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(done));
            return !button(done, {.kind = ButtonKind::Primary});
        });
}

} // namespace b2op::ui
