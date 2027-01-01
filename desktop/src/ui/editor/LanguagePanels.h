#pragma once

#include "LanguageUi.h"
#include "TextSearch.h"
#include "ui/Dialogs.h"
#include "ui/Panels.h"
#include "ui/Widgets.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace b2op::ui
{

/// Diagnostics of every Python file of the open projects, by file.
class ProblemsPanel final : public Panel
{
  public:
    explicit ProblemsPanel(LanguageUi& ui) : m_ui(ui) {}
    std::string id() const override { return "problems"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Panel; }
    void draw() override;

  private:
    LanguageUi& m_ui;
    TreeView m_tree;
    std::map<std::filesystem::path, bool> m_closed;
};

/// The symbols of the file in the editor used last.
class OutlinePanel final : public Panel
{
  public:
    explicit OutlinePanel(LanguageUi& ui) : m_ui(ui) {}
    std::string id() const override { return "outline"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Primary; }
    std::string joins() const override { return "explorer"; }
    void draw() override;
    const std::vector<lsp::Symbol>& symbols() const { return m_symbols; }

  private:
    LanguageUi& m_ui;
    TreeView m_tree;
    std::filesystem::path m_file;
    int m_version = -1;
    int m_request = 0;
    /// Of the text that m_request is about.
    int m_requestVersion = 0;
    std::chrono::steady_clock::time_point m_due;
    std::vector<lsp::Symbol> m_symbols;
};

/// Text and regular expressions in every text file of the open projects, with replace, as in
/// VS Code; also shows the references found last. The search itself is LanguageUi::search().
class SearchPanel final : public Panel
{
  public:
    SearchPanel(LanguageUi& ui, Dialogs& dialogs) : m_ui(ui), m_dialogs(dialogs) {}
    std::string id() const override { return "search"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Primary; }
    void draw() override;

    /// To the search field, with the text selected in the editor if there is one; `replace`
    /// opens the replace field too.
    void start(bool replace);

  private:
    void drawFields();
    void drawResults();
    void drawReferences();
    void askReplaceAll();

    LanguageUi& m_ui;
    Dialogs& m_dialogs;
    TreeView m_tree;
    bool m_replaceOpen = false;
    bool m_detailsOpen = false;
    bool m_focus = false;
    /// Files whose matches are folded away: (project, path).
    std::set<std::pair<int, std::string>> m_closed;
    unsigned m_referencesSeen = 0;
    bool m_showReferences = false;
};

} // namespace b2op::ui
