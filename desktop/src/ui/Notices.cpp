#include "ui/Notices.h"

#include "i18n/Translations.h"
#include "ui/FramePacer.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <limits>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

void Notices::show(NoticeKind kind, std::string text)
{
    const double duration = kind == NoticeKind::Error     ? std::numeric_limits<double>::infinity()
                            : kind == NoticeKind::Warning ? 10
                                                          : 5;
    const auto same =
        std::ranges::find_if(m_notices, [&](const Notice& n) { return n.kind == kind && n.text == text; });
    if (same != m_notices.end())
        same->left = duration;
    else
        m_notices.push_back({m_nextNumber++, kind, std::move(text), duration});
}

std::shared_ptr<Progress> Notices::startProgress(std::string title)
{
    auto progress = std::make_shared<Progress>(std::move(title));
    m_progress.push_back(progress);
    return progress;
}

void Notices::draw()
{
    const ImGuiViewport& screen = *ImGui::GetMainViewport();
    const float width = std::min(px(340), screen.WorkSize.x - px(24));
    const float right = screen.WorkPos.x + screen.WorkSize.x - px(12);
    float bottom = screen.WorkPos.y + screen.WorkSize.y - px(12);

    /// Draws a card above the ones before; returns whether the mouse is over it.
    const auto card = [&](const std::string& id, ImU32 border, auto&& content) {
        ImGui::SetNextWindowPos({right, bottom}, ImGuiCond_Always, {1, 1});
        ImGui::SetNextWindowSize({width, 0});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, palette().menuBg);
        ImGui::PushStyleColor(ImGuiCol_Border, border);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(12), px(9)});
        ImGui::Begin(id.c_str(), nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize);
        // Above panels that were clicked since.
        if (!ImGui::GetTopMostPopupModal())
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        content();
        const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        bottom -= ImGui::GetWindowHeight() + px(8);
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        return hovered;
    };

    const double passed = static_cast<double>(ImGui::GetIO().DeltaTime);
    int dismissed = 0;
    for (auto notice = m_notices.rbegin(); notice != m_notices.rend(); ++notice)
    {
        const Palette& p = palette();
        const char* icon = icons::kInfo;
        ImU32 colour = p.accent;
        if (notice->kind == NoticeKind::Success)
        {
            icon = icons::kCircleCheck;
            colour = p.okText;
        }
        else if (notice->kind == NoticeKind::Warning)
        {
            icon = icons::kTriangleAlert;
            colour = p.warnText;
        }
        else if (notice->kind == NoticeKind::Error)
        {
            icon = icons::kOctagonAlert;
            colour = p.danger;
        }
        const bool hovered = card("##notice" + std::to_string(notice->number), mix(p.border, colour, 0.5f), [&] {
            ImGui::PushStyleColor(ImGuiCol_Text, colour);
            ImGui::TextUnformatted(icon);
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::BeginGroup();
            richText(notice->text, {.width = ImGui::GetContentRegionAvail().x - iconButtonWidth()});
            ImGui::EndGroup();
            ImGui::SameLine(ImGui::GetWindowWidth() - iconButtonWidth() - px(6));
            if (iconButton("dismiss", icons::kX, tr("desktop.notices.dismiss")))
                dismissed = notice->number;
        });
        if (!hovered)
        {
            notice->left -= passed;
            if (notice->left < 3600)
                wantFrameIn(std::max(notice->left, 0.0));
        }
    }
    std::erase_if(m_notices, [&](const Notice& n) { return n.left <= 0 || n.number == dismissed; });

    std::erase_if(m_progress, [](const std::weak_ptr<Progress>& p) { return p.expired(); });
    // A copy of the list, because cancelling may end an operation.
    const std::vector<std::weak_ptr<Progress>> running = m_progress;
    int number = 0;
    for (const std::weak_ptr<Progress>& weak : running)
    {
        const std::shared_ptr<Progress> progress = weak.lock();
        if (!progress)
            continue;
        card("##progress" + std::to_string(number++), palette().border, [&] {
            const bool cancellable = progress->m_cancel && !progress->m_cancelled;
            const std::string cancel = tr("common.cancel");
            const float space =
                ImGui::GetContentRegionAvail().x - (cancellable ? buttonWidth(cancel, {.small = true}) + px(8) : 0);
            ImGui::TextUnformatted(fitText(progress->m_title, space).c_str());
            if (cancellable)
            {
                ImGui::SameLine(ImGui::GetWindowWidth() - buttonWidth(cancel, {.small = true}) - px(12));
                if (button(cancel, {.kind = ButtonKind::Muted, .small = true}))
                {
                    progress->m_cancelled = true;
                    const std::function<void()> cancelled = std::move(progress->m_cancel);
                    cancelled();
                }
            }
            progressBar(progress->m_fraction, ImGui::GetContentRegionAvail().x);
            if (!progress->m_detail.empty())
                helpText(progress->m_detail);
        });
    }
}

} // namespace b2op::ui
