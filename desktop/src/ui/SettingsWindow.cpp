#include "ui/SettingsWindow.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "ui/CommandPalette.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <fmt/format.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace b2op::ui
{

using i18n::tr;
using namespace settings;

namespace
{

struct SectionInfo
{
    SettingsWindow::Section section;
    const char* titleKey;
    const char* icon;
};

constexpr std::array<SectionInfo, 8> kSections{{
    {SettingsWindow::Section::General, "settings.sections.general", icons::kSettings},
    {SettingsWindow::Section::Blocks, "settings.sections.blocks", icons::kPuzzle},
    {SettingsWindow::Section::Visual, "settings.sections.visual", icons::kLayoutDashboard},
    {SettingsWindow::Section::Code, "settings.sections.code", icons::kCode},
    {SettingsWindow::Section::Device, "settings.sections.device", icons::kUsb},
    {SettingsWindow::Section::Run, "settings.sections.run", icons::kPlay},
    {SettingsWindow::Section::Shortcuts, "desktop.settings.shortcuts", icons::kKeyboard},
    {SettingsWindow::Section::Tools, "desktop.settings.tools", icons::kWrench},
}};

constexpr float kControlWidth = 220;

} // namespace

// ── ToolStatus ───────────────────────────────────────────────────────────────────────────

struct ToolStatus::Shared
{
    ToolStatus* owner;
    int search = 0;
};

ToolStatus::ToolStatus(base::MainQueue& queue, std::optional<std::filesystem::path> bundledTools)
    : m_queue(queue), m_bundledTools(std::move(bundledTools)), m_shared(std::make_shared<Shared>(this))
{
}

ToolStatus::~ToolStatus() = default;

void ToolStatus::search(std::map<base::Tool, std::filesystem::path> chosen)
{
    base::ToolLocator::Options options;
    options.settings = std::move(chosen);
    options.bundledTools = m_bundledTools;
    m_searching = true;
    const int number = ++m_shared->search;
    // The old thread is told to stop and joined here; it ends the program it waits for.
    m_thread = std::jthread([&queue = m_queue, shared = std::weak_ptr(m_shared), number,
                             locator = base::ToolLocator(std::move(options))](const std::stop_token& stop) {
        std::map<base::Tool, base::ToolLookup> results;
        for (const base::Tool tool : base::allTools())
            results.emplace(tool, locator.locate(tool, stop));
        if (stop.stop_requested())
            return;
        queue.post([shared, number, results = std::move(results)]() mutable {
            const std::shared_ptr<Shared> alive = shared.lock();
            if (!alive || alive->search != number)
                return;
            alive->owner->m_results = std::move(results);
            alive->owner->m_searching = false;
        });
    });
}

const base::ToolLookup* ToolStatus::result(base::Tool tool) const
{
    const auto found = m_results.find(tool);
    return found == m_results.end() ? nullptr : &found->second;
}

// ── Window ───────────────────────────────────────────────────────────────────────────────

void SettingsWindow::open(std::optional<Section> section)
{
    if (section)
    {
        m_section = *section;
        m_query.clear();
    }
    m_open = m_focus = true;
}

void SettingsWindow::draw()
{
    if (!m_open)
        return;
    const ImGuiViewport& screen = *ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(
        {std::min(px(820), screen.WorkSize.x - px(40)), std::min(px(600), screen.WorkSize.y - px(40))},
        ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(screen.GetWorkCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSizeConstraints({px(520), px(320)}, {FLT_MAX, FLT_MAX});
    if (m_focus)
        ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, palette().surface);
    const std::string name = std::string(icons::kSettings) + "  " + tr("settings.title") + "###settings";
    const bool visible =
        ImGui::Begin(name.c_str(), &m_open,
                     ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!visible)
    {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && m_recording.empty() && m_query.empty() &&
        !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetTopMostPopupModal())
        m_open = false;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, palette().panelAltBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(8), px(8)});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
    ImGui::BeginChild("sections", {px(200), 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    searchField("search", m_query, tr("desktop.settings.search"), m_focus);
    m_focus = false;
    ImGui::Dummy({0, px(2)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    for (const SectionInfo& info : kSections)
    {
        RowLook look;
        look.icon = info.icon;
        look.selected = m_query.empty() && info.section == m_section;
        if (listRow(info.titleKey, tr(info.titleKey), look).clicked)
        {
            m_section = info.section;
            m_query.clear();
        }
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();

    ImGui::SameLine(0, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(18), px(12)});
    // A window of its own for each section keeps their scroll positions apart.
    const std::string content = m_query.empty() ? "content" + std::to_string(static_cast<int>(m_section)) : "results";
    ImGui::BeginChild(content.c_str(), {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                      // The keys of a new shortcut must not move the focus or press the button.
                      m_recording.empty() ? ImGuiWindowFlags_None : ImGuiWindowFlags_NoNavInputs);
    ImGui::PopStyleVar();
    m_rows = 0;
    if (m_query.empty())
    {
        drawSection(m_section);
    }
    else
    {
        for (const SectionInfo& info : kSections)
            drawSection(info.section);
        if (m_rows == 0)
            emptyNote(tr("desktop.settings.noMatch", {{"query", m_query}}), icons::kSearch);
    }
    ImGui::EndChild();
    ImGui::End();
}

void SettingsWindow::drawSection(Section section)
{
    ImGui::PushID(static_cast<int>(section));
    m_group.clear();
    switch (section)
    {
    case Section::General:
        drawGeneral();
        break;
    case Section::Blocks:
        drawBlocks();
        break;
    case Section::Visual:
        drawVisual();
        break;
    case Section::Code:
        drawCode();
        break;
    case Section::Device:
        drawDevice();
        break;
    case Section::Run:
        drawRun();
        break;
    case Section::Shortcuts:
        drawShortcuts();
        break;
    case Section::Tools:
        drawTools();
        break;
    }
    ImGui::PopID();
}

// ── Rows ─────────────────────────────────────────────────────────────────────────────────

void SettingsWindow::group(std::string title, std::vector<std::string_view> reset)
{
    m_group = std::move(title);
    m_groupReset = std::move(reset);
}

bool SettingsWindow::matches(const std::string& label, const std::string& help) const
{
    // Words of the search in any order, each somewhere in the texts.
    for (const std::string_view word : base::split(m_query, ' '))
    {
        if (!word.empty() && !containsText(label, word) && !containsText(help, word) && !containsText(m_group, word))
            return false;
    }
    return true;
}

void SettingsWindow::drawGroupTitle()
{
    if (m_group.empty())
        return;
    ImGui::Dummy({0, m_rows > 0 ? px(10) : 0});
    sectionTitle(m_group);
    const bool changed =
        std::ranges::any_of(m_groupReset, [&](std::string_view path) { return m_needs.settings.isSet(path); });
    if (changed)
    {
        const std::string reset = tr("common.resetToDefaults");
        ImGui::PushID(m_group.c_str());
        ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x -
                        buttonWidth(reset, {.small = true}));
        if (button(reset, {.kind = ButtonKind::Muted, .small = true}))
        {
            for (const std::string_view path : m_groupReset)
                m_needs.settings.reset(path);
        }
        ImGui::PopID();
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + ImGui::GetContentRegionAvail().x, at.y + px(1)},
                                              palette().border);
    ImGui::Dummy({0, px(2)});
    m_group.clear();
}

bool SettingsWindow::beginRow(std::string_view id, const std::string& label, const std::string& help)
{
    if (!matches(label, help))
        return false;
    drawGroupTitle();
    ++m_rows;
    ImGui::PushID(id.data(), id.data() + id.size());
    const float width = ImGui::GetContentRegionAvail().x;
    const float control = std::min(px(kControlWidth), width / 2);
    m_rowTop = ImGui::GetCursorPosY();
    m_rowControlX = ImGui::GetCursorPosX() + width - control;

    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(m_rowControlX - px(16));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label.c_str());
    ImGui::PopTextWrapPos();
    if (!help.empty())
    {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - px(4));
        richText(help, {.colour = palette().dimText, .size = kSmallTextSize, .width = width - control - px(16)});
    }
    ImGui::EndGroup();
    m_rowHelpBottom = ImGui::GetCursorPosY();
    ImGui::SetCursorPos({m_rowControlX, m_rowTop});
    ImGui::BeginGroup();
    ImGui::PushItemWidth(control);
    return true;
}

void SettingsWindow::endRow()
{
    ImGui::PopItemWidth();
    ImGui::EndGroup();
    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), m_rowHelpBottom));
    ImGui::Dummy({0, px(3)});
    ImGui::PopID();
}

void SettingsWindow::note(const std::string& text)
{
    if (m_query.empty())
    {
        drawGroupTitle();
        helpText(text);
        ImGui::Dummy({0, px(4)});
    }
}

void SettingsWindow::row(const BoolSetting& setting, std::string_view labelKey, std::string_view helpKey)
{
    if (!beginRow(setting.path, tr(labelKey), helpKey.empty() ? std::string() : tr(helpKey)))
        return;
    bool value = m_needs.settings.get(setting);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
    if (toggle("value", value))
        m_needs.settings.set(setting, value);
    endRow();
}

void SettingsWindow::row(const NumberSetting& setting, std::string_view labelKey, std::string_view helpKey,
                         const char* unit)
{
    if (!beginRow(setting.path, tr(labelKey), helpKey.empty() ? std::string() : tr(helpKey)))
        return;
    double value = m_needs.settings.get(setting);
    ImGui::SetNextItemWidth(px(110));
    if (numberField("##value", value, {.min = setting.min, .max = setting.max, .step = setting.step, .unit = unit}))
        m_needs.settings.set(setting, value);
    endRow();
}

void SettingsWindow::row(const ChoiceSetting& setting, std::string_view labelKey, std::string_view helpKey,
                         std::vector<std::string_view> optionKeys)
{
    if (!beginRow(setting.path, tr(labelKey), helpKey.empty() ? std::string() : tr(helpKey)))
        return;
    // A key starting with '-' is a value the program cannot do yet: kept in the file, offered
    // only while it is the one set.
    std::string value(m_needs.settings.get(setting));
    std::vector<Option> options;
    for (std::size_t i = 0; i < setting.values.size(); ++i)
    {
        std::string_view key = optionKeys.at(i);
        const bool hidden = key.starts_with('-');
        if (hidden)
            key.remove_prefix(1);
        if (!hidden || value == setting.values[i])
            options.push_back({setting.values[i], tr(key)});
    }
    if (selectField("##value", value, options))
        m_needs.settings.set(setting, value);
    endRow();
}

void SettingsWindow::slider(const NumberSetting& setting, std::string_view labelKey, std::string_view helpKey)
{
    if (!beginRow(setting.path, tr(labelKey), helpKey.empty() ? std::string() : tr(helpKey)))
        return;
    auto value = static_cast<float>(m_needs.settings.get(setting));
    const std::string shown = tr("settings.units.scale", {{"value", fmt::format("{:.2f}", value)}});
    if (ImGui::SliderFloat("##value", &value, static_cast<float>(setting.min), static_cast<float>(setting.max),
                           shown.c_str(), ImGuiSliderFlags_AlwaysClamp))
    {
        const double steps = std::round(static_cast<double>(value) / setting.step);
        m_needs.settings.set(setting, steps * setting.step);
    }
    endRow();
}

// ── Sections ─────────────────────────────────────────────────────────────────────────────

void SettingsWindow::drawGeneral()
{
    Settings& s = m_needs.settings;
    group(tr("settings.general.languageGroup"));
    if (beginRow(kLanguage.path, tr("settings.general.language"), tr("settings.general.languageHelp")))
    {
        std::vector<Option> options{
            {i18n::kAutomatic, tr("settings.general.languageAuto", {{"language", m_needs.automaticLanguage()}})}};
        for (const i18n::Language& language : i18n::translations().languages())
            options.push_back({language.code, language.name});
        std::string value = s.get(kLanguage);
        if (std::ranges::find(options, value, &Option::value) == options.end())
            value = i18n::kAutomatic;
        if (selectField("##value", value, options))
            s.set(kLanguage, value);
        endRow();
    }

    group(tr("desktop.settings.projects"));
    if (beginRow(kProjectsFolder.path, tr("desktop.settings.projectsFolder"),
                 tr("desktop.settings.projectsFolderHelp")))
    {
        const std::filesystem::path folder = m_needs.projectsFolder();
        ImGui::PushFont(fonts().code, kSmallTextSize - 1);
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(base::pathToUtf8(folder).c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        if (button(tr("desktop.tools.choose"), {.icon = icons::kFolderOpen, .small = true}))
        {
            PickRequest request;
            request.mode = PickRequest::Mode::OpenFolder;
            request.title = tr("desktop.settings.projectsFolder");
            request.folder = folder;
            m_needs.picker.pick(std::move(request), [this](std::optional<std::filesystem::path> chosen) {
                if (chosen)
                    m_needs.settings.set(kProjectsFolder, base::pathToUtf8(*chosen));
            });
        }
        if (s.isSet(kProjectsFolder.path))
        {
            ImGui::SameLine();
            if (button(tr("desktop.shortcuts.reset"),
                       {.kind = ButtonKind::Muted, .icon = icons::kUndo2, .small = true}))
                s.reset(kProjectsFolder.path);
        }
        endRow();
    }

    group(tr("settings.general.appearance"));
    row(kDarkMode, "settings.general.darkMode", "settings.general.darkModeHelp");
    row(kSystemTitleBar, "desktop.settings.systemTitleBar", "desktop.settings.systemTitleBarHelp");
    if (beginRow(kZoom.path, tr("desktop.settings.zoom"), tr("desktop.settings.zoomHelp")))
    {
        // Buttons instead of a slider, which would grow away under the mouse.
        double zoom = s.get(kZoom);
        if (iconButton("out", icons::kMinus, tr("desktop.commands.zoomOut"), {.enabled = zoom > kZoom.min}))
            s.set(kZoom, zoom - kZoom.step);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%3.0f%%", zoom * 100);
        ImGui::SameLine();
        if (iconButton("in", icons::kPlus, tr("desktop.commands.zoomIn"), {.enabled = zoom < kZoom.max}))
            s.set(kZoom, zoom + kZoom.step);
        endRow();
    }

    group(tr("desktop.shell.layout"), {kSidebarSide.path, kPanelPosition.path, kPanelAlignment.path});
    row(kSidebarSide, "desktop.settings.sidebarSide", "desktop.settings.sidebarSideHelp",
        {"desktop.shell.left", "desktop.shell.right"});
    row(kPanelPosition, "desktop.shell.position", "desktop.settings.panelPositionHelp",
        {"desktop.shell.bottom", "desktop.shell.top", "desktop.shell.left", "desktop.shell.right"});
    row(kPanelAlignment, "desktop.shell.alignment", "desktop.settings.panelAlignmentHelp",
        {"desktop.shell.center", "desktop.shell.justify", "desktop.shell.left", "desktop.shell.right"});

    drawPanelLabels();

    group(tr("desktop.settings.drawing"));
    if (beginRow(kRenderer.path, tr("desktop.settings.renderer"),
                 tr("desktop.settings.rendererHelp", {{"current", m_needs.renderer()}})))
    {
        const std::vector<Option> options{{"auto", tr("desktop.settings.rendererAuto")},
                                          {"gpu", tr("desktop.settings.rendererGpu")},
                                          {"software", tr("desktop.settings.rendererSoftware")}};
        std::string value(s.get(kRenderer));
        if (selectField("##value", value, options))
            s.set(kRenderer, value);
        endRow();
    }

    group(tr("settings.general.notifications"));
    row(kFirmwareNotifications, "settings.general.fwNotifications", "desktop.settings.fwNotificationsHelp");
    row(kAppUpdateCheck, "desktop.settings.appUpdates", "desktop.settings.appUpdatesHelp");
}

void SettingsWindow::drawPanelLabels()
{
    group(tr("desktop.settings.panelLabels"), {kPanelLabels, kPanelCloseButtons.path});
    note(tr("desktop.settings.panelLabelsHelp"));
    const std::vector<Option> options{{"auto", tr("desktop.panels.labelAuto")},
                                      {"icon", tr("desktop.panels.labelIcon")},
                                      {"name", tr("desktop.panels.labelName")}};
    constexpr std::array kLabels{PanelLabel::Auto, PanelLabel::IconOnly, PanelLabel::Name};
    PanelRegistry& panels = m_needs.panels;
    for (const PanelRegistry::Entry& entry : panels.all())
    {
        const Panel& panel = *entry.panel;
        const std::string id = "panelLabel:" + panel.id();
        if (!beginRow(id, std::string(panel.icon()) + "  " + panel.title()))
            continue;
        const auto current = static_cast<std::size_t>(std::ranges::find(kLabels, panels.label(panel.id())) -
                                                      kLabels.begin());
        std::string value(options.at(current).value);
        if (selectField("##value", value, options))
        {
            const auto chosen = std::ranges::find(options, value, &Option::value) - options.begin();
            panels.setLabel(panel.id(), kLabels.at(static_cast<std::size_t>(chosen)));
        }
        endRow();
    }
    row(kPanelCloseButtons, "desktop.settings.panelCloseButtons", "desktop.settings.panelCloseButtonsHelp");
}

void SettingsWindow::drawBlocks()
{
    group(tr("settings.blocks.toolbox"), {kShowAdvancedBlocks.path, kToolboxBlockScale.path});
    row(kShowAdvancedBlocks, "settings.blocks.showAdvanced", "settings.blocks.showAdvancedHelp");
    slider(kToolboxBlockScale, "settings.blocks.blockSize");

    settings::Settings& s = m_needs.settings;
    group(tr("desktop.settings.blockLook"), {kBlockArea.path});
    if (beginRow(kBlockArea.path, tr("desktop.settings.blockArea"), tr("desktop.settings.blockAreaHelp")))
    {
        const std::vector<Option> options{{"auto", tr("desktop.settings.blockAreaAuto")},
                                          {"light", tr("desktop.settings.blockAreaLight")},
                                          {"dark", tr("desktop.settings.blockAreaDark")}};
        std::string value(s.get(kBlockArea));
        if (selectField("##value", value, options))
            s.set(kBlockArea, value);
        endRow();
    }

    group(tr("desktop.settings.blockMouse"), {kBlockWheel.path});
    if (beginRow(kBlockWheel.path, tr("desktop.settings.blockWheel"), tr("desktop.settings.blockWheelHelp")))
    {
        const std::vector<Option> options{{"zoom", tr("desktop.settings.blockWheelZoom")},
                                          {"scroll", tr("desktop.settings.blockWheelScroll")}};
        std::string value(s.get(kBlockWheel));
        if (selectField("##value", value, options))
            s.set(kBlockWheel, value);
        endRow();
    }
}

void SettingsWindow::drawVisual()
{
    group(tr("settings.visual.rotating"), {kRotateNear.path, kRotateFar.path, kRotateDistance.path});
    note(tr("settings.visual.rotatingNote"));
    const std::string& degrees = tr("settings.units.degrees");
    row(kRotateNear, "settings.visual.stepNear", {}, degrees.c_str());
    row(kRotateFar, "settings.visual.stepFar", {}, degrees.c_str());
    row(kRotateDistance, "settings.visual.switchDistance", "settings.visual.switchDistanceHelp",
        tr("settings.units.px").c_str());
}

void SettingsWindow::drawCode()
{
    // Not shown until the code editor can do them: ligatures, font family, wrapping at a column,
    // the side of the minimap, sticky scroll, bracket pair guides, smooth caret, scrolling past the
    // end, the suggestion preview. Their values stay in the file.
    const std::string& px = tr("settings.units.px");
    group(tr("settings.code.font"), {kFontSize.path, kLineHeight.path});
    row(kFontSize, "settings.code.fontSize", {}, px.c_str());
    row(kLineHeight, "settings.code.lineHeight", "settings.code.lineHeightHelp", px.c_str());

    group(tr("settings.code.indentation"), {kTabSize.path, kInsertSpaces.path, kDetectIndentation.path});
    if (beginRow(kTabSize.path, tr("settings.code.tabSize")))
    {
        std::vector<Option> options;
        for (const auto& [value, count] : {std::pair<const char*, int>{"2", 2}, {"4", 4}, {"8", 8}})
            options.push_back({value, tr("settings.code.tabSizeOption", {{"count", count}})});
        std::string value = std::to_string(m_needs.settings.getInt(kTabSize));
        if (selectField("##value", value, options))
            m_needs.settings.set(kTabSize, std::stoi(value));
        endRow();
    }
    row(kInsertSpaces, "settings.code.insertSpaces", "settings.code.insertSpacesHelp");
    row(kDetectIndentation, "settings.code.detectIndentation", "settings.code.detectIndentationHelp");

    group(tr("settings.code.display"), {kWordWrap.path, kLineNumbers.path, kMinimap.path, kRenderWhitespace.path,
                                        kLineHighlight.path, kBracketColours.path, kIndentGuides.path, kFolding.path});
    row(kWordWrap, "settings.code.wordWrap", {},
        {"common.off", "settings.code.wrapAtEdge", "-settings.code.wrapAtColumn", "-settings.code.wrapBounded"});
    row(kLineNumbers, "settings.code.lineNumbers", {}, {"common.on", "settings.code.relative", "common.off"});
    row(kMinimap, "settings.code.minimap");
    row(kRenderWhitespace, "settings.code.showWhitespace", {},
        {"common.never", "-settings.code.wsSelection", "-settings.code.wsBoundary", "-settings.code.wsTrailing",
         "common.always"});
    row(kLineHighlight, "settings.code.highlightLine", {},
        {"settings.code.hlLine", "-settings.code.hlGutter", "-settings.code.hlAll", "common.off"});
    row(kBracketColours, "settings.code.bracketColours");
    row(kIndentGuides, "settings.code.indentGuides");
    row(kFolding, "settings.code.folding");

    group(tr("settings.code.cursorScrolling"),
          {kCursorStyle.path, kCursorBlinking.path, kSmoothScrolling.path, kWheelZoom.path});
    row(kCursorStyle, "settings.code.cursorStyle", {},
        {"settings.code.cursorLine", "settings.code.cursorLineThin", "settings.code.cursorBlock",
         "settings.code.cursorBlockOutline", "settings.code.cursorUnderline", "settings.code.cursorUnderlineThin"});
    row(kCursorBlinking, "settings.code.cursorBlinking", {},
        {"settings.code.blinkBlink", "-settings.code.blinkSmooth", "-settings.code.blinkPhase",
         "-settings.code.blinkExpand", "settings.code.blinkSolid"});
    row(kSmoothScrolling, "settings.code.smoothScrolling");
    row(kWheelZoom, "settings.code.wheelZoom");

    group(tr("settings.code.editing"), {kAutoCloseBrackets.path, kAutoCloseQuotes.path});
    // The editor closes brackets and quotes together; "never" for both switches it off.
    const std::vector<std::string_view> autoClose{"settings.code.languageDefault", "-common.always",
                                                  "-settings.code.beforeWhitespace", "common.never"};
    row(kAutoCloseBrackets, "settings.code.autoCloseBrackets", {}, autoClose);
    row(kAutoCloseQuotes, "settings.code.autoCloseQuotes", {}, autoClose);

    group(tr("settings.code.suggestions"), {kQuickSuggestions.path, kAcceptOnEnter.path, kParameterHints.path});
    row(kQuickSuggestions, "settings.code.quickSuggestions", "settings.code.quickSuggestionsHelp");
    row(kAcceptOnEnter, "settings.code.acceptOnEnter", "settings.code.acceptOnEnterHelp",
        {"common.on", "-settings.code.smart", "common.off"});
    row(kParameterHints, "settings.code.parameterHints", "settings.code.parameterHintsHelp");
}

void SettingsWindow::drawDevice()
{
    group(tr("settings.device.fsAccess"));
    row(kAllowRoot, "settings.device.allowRoot", "settings.device.allowRootHelp");
    group(tr("settings.device.connection"));
    row(kAutoReconnect, "settings.device.autoReconnect", "desktop.settings.autoReconnectHelp");
    group(tr("settings.device.debugging"));
    row(kBleEchoOverUsb, "settings.device.bleEcho", "settings.device.bleEchoHelp");
    row(kSimulatedHubs, "desktop.settings.simulatedHubs", "desktop.settings.simulatedHubsHelp");
}

void SettingsWindow::drawRun()
{
    struct Kind
    {
        const ChoiceSetting& mode;
        const NumberSetting& delay;
        const char* label;
        const char* help;
    };
    const Kind kinds[] = {
        {kReloadBlocksMode, kReloadBlocksDelay, "settings.run.blocksFiles", "settings.run.blocksFilesHelp"},
        {kReloadScenesMode, kReloadScenesDelay, "settings.run.sceneFiles", "settings.run.sceneFilesHelp"},
        {kReloadPythonMode, kReloadPythonDelay, "settings.run.pythonFiles", "settings.run.pythonFilesHelp"},
    };
    std::vector<std::string_view> paths;
    for (const Kind& kind : kinds)
        paths.insert(paths.end(), {kind.mode.path, kind.delay.path});
    group(tr("settings.run.autoReload"), paths);
    note(tr("settings.run.autoReloadNote"));
    Settings& s = m_needs.settings;
    for (const Kind& kind : kinds)
    {
        if (!beginRow(kind.mode.path, tr(kind.label), tr(kind.help)))
            continue;
        const std::vector<Option> options{{"off", tr("common.off")},
                                          {"delay", tr("settings.run.modeDelay")},
                                          {"focus", tr("settings.run.modeFocus")}};
        std::string mode(s.get(kind.mode));
        if (selectField("##mode", mode, options))
            s.set(kind.mode, mode);
        if (mode == "delay")
        {
            double delay = s.get(kind.delay);
            ImGui::SetNextItemWidth(px(110));
            if (numberField("##delay", delay,
                            {.min = kind.delay.min,
                             .max = kind.delay.max,
                             .step = kind.delay.step,
                             .unit = tr("settings.units.seconds").c_str()}))
                s.set(kind.delay, delay);
        }
        endRow();
    }
}

void SettingsWindow::drawShortcuts()
{
    group(tr("desktop.settings.shortcuts"));
    note(tr("desktop.shortcuts.note"));
    Settings& s = m_needs.settings;
    Commands& commands = m_needs.commands;
    const std::map<std::string, std::string> changed = s.shortcuts();

    for (const Command& command : commands.all())
    {
        if (command.hidden || !beginRow(command.id, command.title()))
            continue;
        const bool recording = m_recording == command.id;
        const std::string keys = toString(commands.shortcut(command));
        const std::string shown = recording      ? tr("desktop.shortcuts.pressKeys")
                                  : keys.empty() ? tr("desktop.shortcuts.none")
                                                 : keys;
        ImGui::PushStyleColor(ImGuiCol_Button, recording ? palette().activeBg : palette().inputBg);
        ImGui::PushStyleColor(ImGuiCol_Text, keys.empty() && !recording ? palette().dimText : palette().text);
        if (ImGui::Button((shown + "###keys").c_str(), {px(160), 0}))
        {
            m_recording = recording ? "" : command.id;
            m_recordingError.clear();
        }
        else if (recording)
        {
            if (const std::optional<Shortcut> pressed = pressedShortcut())
            {
                const Command* owner = commands.shortcutOwner(*pressed, command);
                if (*pressed == ImGuiKey_Escape)
                    m_recording.clear();
                else if (*pressed == ImGuiKey_Delete || *pressed == ImGuiKey_Backspace)
                    s.setShortcut(command.id, "");
                else if (!isUsableShortcut(*pressed))
                    m_recordingError = tr("desktop.shortcuts.needsModifier");
                else if (owner)
                    m_recordingError = tr("desktop.shortcuts.conflict", {{"command", owner->title()}});
                else
                    s.setShortcut(command.id, toString(*pressed));
                if (*pressed == ImGuiKey_Delete || *pressed == ImGuiKey_Backspace ||
                    (isUsableShortcut(*pressed) && !owner))
                    m_recording.clear();
            }
        }
        ImGui::PopStyleColor(2);
        if (changed.contains(command.id))
        {
            ImGui::SameLine();
            if (iconButton("reset", icons::kUndo2, tr("desktop.shortcuts.reset")))
                s.resetShortcut(command.id);
        }
        if (recording && !m_recordingError.empty())
            fieldError(m_recordingError);
        endRow();
    }
}

bool SettingsWindow::isRecording() const
{
    return m_open && !m_recording.empty();
}

void SettingsWindow::drawTools()
{
    group(tr("desktop.settings.tools"));
    note(tr("desktop.tools.note"));
    Settings& s = m_needs.settings;
    ToolStatus& status = m_needs.tools;
    const std::map<base::Tool, std::filesystem::path> chosen = s.tools();
    if (!status.isSearching() && !status.result(base::Tool::Python))
        status.search(chosen);

    const auto help = [](base::Tool tool) {
        switch (tool)
        {
        case base::Tool::Python:
            return tr("desktop.tools.pythonHelp");
        case base::Tool::Esptool:
            return tr("desktop.tools.esptoolHelp");
        case base::Tool::Ty:
            break;
        }
        return tr("desktop.tools.tyHelp");
    };
    const auto origin = [](base::ToolOrigin from) {
        switch (from)
        {
        case base::ToolOrigin::Settings:
            return tr("desktop.tools.originSettings");
        case base::ToolOrigin::Bundled:
            return tr("desktop.tools.originBundled");
        case base::ToolOrigin::Path:
            return tr("desktop.tools.originPath");
        case base::ToolOrigin::WellKnown:
            break;
        }
        return tr("desktop.tools.originWellKnown");
    };

    for (const base::Tool tool : base::allTools())
    {
        const std::string name(base::toolName(tool));
        if (!beginRow(name, name, help(tool)))
            continue;
        const base::ToolLookup* lookup = status.result(tool);
        if (status.isSearching())
        {
            spinner();
            ImGui::SameLine();
            ImGui::TextUnformatted(tr("desktop.tools.searching").c_str());
        }
        else if (lookup && lookup->tool)
        {
            const base::ToolInfo& info = *lookup->tool;
            helpText(
                tr("desktop.tools.found", {{"version", info.version.toString()}, {"origin", origin(info.origin)}}));
            const std::string path = base::pathToUtf8(info.program);
            ImGui::PushFont(fonts().code, kSmallTextSize - 1);
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(path.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
        else if (lookup)
        {
            fieldError(tr(lookup->tool.error()));
        }
        if (button(tr("desktop.tools.choose"), {.icon = icons::kFolderOpen, .small = true}))
        {
            PickRequest request;
            request.title = name;
            const auto current = chosen.find(tool);
            if (current != chosen.end())
                request.folder = current->second.parent_path();
            m_needs.picker.pick(std::move(request), [this, tool](std::optional<std::filesystem::path> file) {
                if (!file)
                    return;
                m_needs.settings.setTool(tool, *file);
                m_needs.tools.search(m_needs.settings.tools());
            });
        }
        if (chosen.contains(tool) &&
            button(tr("desktop.tools.automatic"), {.kind = ButtonKind::Muted, .icon = icons::kUndo2, .small = true}))
        {
            s.resetTool(tool);
            status.search(s.tools());
        }
        endRow();
    }
    if (m_query.empty() &&
        button(tr("desktop.tools.searchAgain"), {.icon = icons::kRefreshCw, .enabled = !status.isSearching()}))
        status.search(chosen);
}

} // namespace b2op::ui
