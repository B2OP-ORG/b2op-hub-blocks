#pragma once

#include "base/MainQueue.h"
#include "base/ToolLocator.h"
#include "i18n/Languages.h"
#include "settings/Schema.h"
#include "ui/Commands.h"
#include "ui/FilePicker.h"
#include "ui/Panels.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace b2op::ui
{

/// Finds the external programs in the background and keeps the results.
class ToolStatus
{
  public:
    ToolStatus(base::MainQueue& queue, std::optional<std::filesystem::path> bundledTools);
    ~ToolStatus();
    ToolStatus(const ToolStatus&) = delete;
    ToolStatus& operator=(const ToolStatus&) = delete;

    /// Starts a search with these paths from the settings; an older one is given up.
    void search(std::map<base::Tool, std::filesystem::path> chosen);
    bool isSearching() const { return m_searching; }
    /// Nothing while it has never been searched.
    const base::ToolLookup* result(base::Tool tool) const;

  private:
    struct Shared;

    base::MainQueue& m_queue;
    std::optional<std::filesystem::path> m_bundledTools;
    /// Only touched on the main thread. Results that arrive late find it gone or a newer search
    /// in it.
    std::shared_ptr<Shared> m_shared;
    bool m_searching = false;
    std::map<base::Tool, base::ToolLookup> m_results;
    std::jthread m_thread;
};

/// All settings in one window, by section and with a search.
class SettingsWindow
{
  public:
    struct Needs
    {
        settings::Settings& settings;
        Commands& commands;
        FilePicker& picker;
        ToolStatus& tools;
        /// Whose tab labels are settings.
        PanelRegistry& panels;
        /// Name of the language that "Automatic" selects.
        std::function<std::string()> automaticLanguage;
        /// Translated name of the renderer in use.
        std::function<std::string()> renderer;
        /// Where new projects go.
        std::function<std::filesystem::path()> projectsFolder;
    };
    explicit SettingsWindow(Needs needs) : m_needs(std::move(needs)) {}

    enum class Section
    {
        General,
        Blocks,
        Visual,
        Code,
        Device,
        Run,
        Shortcuts,
        Tools,
    };
    void open(std::optional<Section> section = std::nullopt);
    bool isOpen() const { return m_open; }
    /// Waits for a new shortcut: the keys must not run commands now.
    bool isRecording() const;
    void draw();

  private:
    void drawSection(Section section);
    void drawGeneral();
    void drawPanelLabels();
    void drawBlocks();
    void drawVisual();
    void drawCode();
    void drawDevice();
    void drawRun();
    void drawShortcuts();
    void drawTools();

    /// Title above the rows that follow; shown only if one of them is. `reset` names settings
    /// that a button sets back to their defaults.
    void group(std::string title, std::vector<std::string_view> reset = {});
    void drawGroupTitle();
    /// Begins a row: name and help at the left, the control at the right. False if the search
    /// hides it.
    bool beginRow(std::string_view id, const std::string& label, const std::string& help = {});
    void endRow();
    void note(const std::string& text);
    bool matches(const std::string& label, const std::string& help) const;

    void row(const settings::BoolSetting& setting, std::string_view labelKey, std::string_view helpKey = {});
    void row(const settings::NumberSetting& setting, std::string_view labelKey, std::string_view helpKey = {},
             const char* unit = nullptr);
    void row(const settings::ChoiceSetting& setting, std::string_view labelKey, std::string_view helpKey,
             std::vector<std::string_view> optionKeys);
    void slider(const settings::NumberSetting& setting, std::string_view labelKey, std::string_view helpKey = {});

    Needs m_needs;
    bool m_open = false;
    bool m_focus = false;
    Section m_section = Section::General;
    std::string m_query;

    std::string m_group;
    std::vector<std::string_view> m_groupReset;
    float m_rowTop = 0;
    float m_rowControlX = 0;
    float m_rowHelpBottom = 0;
    int m_rows = 0;

    /// Command whose shortcut is being changed.
    std::string m_recording;
    std::string m_recordingError;
};

} // namespace b2op::ui
