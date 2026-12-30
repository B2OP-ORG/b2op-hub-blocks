#include "SetupPage.h"

#include "devices/DeviceUi.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <imgui.h>

#include <utility>

namespace b2op::ui
{

using i18n::tr;
using setup::Finding;
using setup::Item;

namespace
{

#ifdef _WIN32
constexpr const char* kSystem = "windows";
#else
constexpr const char* kSystem = "linux";
#endif

std::string key(Item item, const std::string& part)
{
    return "desktop.setup." + std::string(setup::itemName(item)) + "." + part;
}

} // namespace

SetupPage::SetupPage(Needs needs) : m_needs(std::move(needs))
{
    check();
}

SetupPage::~SetupPage()
{
    for (auto& [item, thread] : m_threads)
        thread.request_stop();
}

std::string SetupPage::title() const
{
    return tr("desktop.setup.title");
}

const char* SetupPage::icon() const
{
    return icons::kWrench;
}

void SetupPage::check()
{
    m_findings.clear();
    ++m_run;
    for (auto& [item, thread] : m_threads)
        thread.request_stop();
    for (const Item item : setup::allItems())
    {
        // Waits for the one before, which ends soon after a stop request.
        m_threads[item] = std::jthread([item, run = m_run, needs = m_needs.setup(), &queue = m_needs.queue,
                                        self = std::weak_ptr(m_self)](const std::stop_token& stop) {
            Finding finding = setup::check(item, needs, stop);
            queue.post([self, run, finding = std::move(finding)]() mutable {
                const std::shared_ptr<SetupPage*> page = self.lock();
                if (page && (*page)->m_run == run)
                    (*page)->m_findings[finding.item] = std::move(finding);
            });
        });
    }
}

void SetupPage::drawItem(Item item)
{
    const Palette& p = palette();
    const auto found = m_findings.find(item);
    const Finding* finding = found == m_findings.end() ? nullptr : &found->second;
    const bool fine = finding && finding->state == Finding::State::Fine;
    const bool problem = finding && finding->state == Finding::State::Problem;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.surface);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(12), px(10)});
    ImGui::BeginChild(std::string(setup::itemName(item)).c_str(), {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    const char* icon = !finding ? icons::kLoaderCircle : fine ? icons::kCircleCheck : problem ? icons::kTriangleAlert : icons::kCircleHelp;
    ImGui::PushStyleColor(ImGuiCol_Text, fine ? p.okText : problem ? p.warnText : p.dimText);
    ImGui::TextUnformatted(icon);
    ImGui::PopStyleColor();
    ImGui::SameLine(px(38));
    ImGui::BeginGroup();
    ImGui::PushFont(fonts().bold, 0);
    ImGui::TextUnformatted(tr(key(item, "name")).c_str());
    ImGui::PopFont();
    // The state in words too: not only by icon and colour.
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tr(!finding  ? "desktop.setup.checking"
                                 : fine    ? "desktop.setup.fine"
                                 : problem ? "desktop.setup.problem"
                                           : "desktop.setup.unknown")
                                  .c_str());
    helpText(tr(key(item, "purpose")));
    if (finding && !finding->detail.empty() && !problem)
    {
        ImGui::PushTextWrapPos(0);
        ImGui::PushStyleColor(ImGuiCol_Text, p.dimText);
        ImGui::TextUnformatted(finding->detail.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }
    if (problem)
    {
        ImGui::Dummy({0, px(2)});
        // It has its own help for ports, with the command to run.
        richText(DeviceUi::explain(*finding->problem));
        const bool explained = item == Item::UsbPorts || item == Item::Bluetooth || item == Item::Program;
        if (!explained || item == Item::Program)
            richText(tr(key(item, item == Item::Program ? "fix" : std::string("fix_") + kSystem)));
        if (!explained && button(tr("desktop.setup.choosePath") + "##settings", {.icon = icons::kSettings, .small = true}))
            m_needs.openSettings();
        if (item == Item::Bluetooth)
            helpText(tr("desktop.setup.bluetooth.withoutIt"));
    }
    else if (finding && finding->state == Finding::State::Unknown)
        helpText(tr(key(item, std::string("plugIn_") + kSystem)));
    ImGui::EndGroup();
    ImGui::EndChild();
    ImGui::Dummy({0, px(2)});
}

void SetupPage::draw()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(20), px(16)});
    ImGui::BeginChild("page", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    // Long lines are hard to read.
    const float width = std::min(ImGui::GetContentRegionAvail().x, px(640));
    ImGui::BeginChild("items", {width, 0}, ImGuiChildFlags_AutoResizeY);
    ImGui::PushFont(fonts().bold, ImGui::GetFontSize() * 1.4f);
    ImGui::TextUnformatted(tr("desktop.setup.title").c_str());
    ImGui::PopFont();
    helpText(tr("desktop.setup.intro"));
    ImGui::Dummy({0, px(6)});
    for (const Item item : setup::allItems())
        drawItem(item);
    ImGui::Dummy({0, px(4)});
    if (button(tr("desktop.setup.again") + "##again", {.icon = icons::kRefreshCw, .enabled = !isChecking()}))
        check();
    ImGui::EndChild();
    ImGui::EndChild();
}

} // namespace b2op::ui
