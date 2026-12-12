#pragma once

#include "LanguageUi.h"
#include "TextSearch.h"
#include "ui/Panels.h"
#include "ui/Widgets.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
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
    PanelPlace place() const override { return PanelPlace::Bottom; }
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
    PanelPlace place() const override { return PanelPlace::LeftBottom; }
    void draw() override;

  private:
    LanguageUi& m_ui;
    TreeView m_tree;
    std::filesystem::path m_file;
    int m_version = -1;
    int m_request = 0;
    std::chrono::steady_clock::time_point m_due;
    std::vector<lsp::Symbol> m_symbols;
};

/// Text and regular expressions in every text file of the open projects, with replace; also
/// shows the references found last.
class SearchPanel final : public Panel
{
  public:
    explicit SearchPanel(LanguageUi& ui) : m_ui(ui) {}
    std::string id() const override { return "search"; }
    std::string title() const override;
    const char* icon() const override;
    PanelPlace place() const override { return PanelPlace::Left; }
    void draw() override;

  private:
    struct FileResult
    {
        int project = 0;
        std::string path;
        std::filesystem::path disk;
        std::vector<SearchMatch> matches;
        std::vector<std::string> lines; ///< the line of each match
    };
    void search();
    void replaceAll();
    void drawReferences();

    LanguageUi& m_ui;
    TreeView m_tree;
    SearchQuery m_query;
    std::string m_replacement;
    bool m_replaceOpen = false;
    SearchQuery m_searched;
    std::string m_searchedReplacement;
    std::map<int, unsigned> m_revisions;
    std::vector<FileResult> m_results;
    std::size_t m_total = 0;
    std::string m_error;
    bool m_focus = false;
    unsigned m_referencesSeen = 0;
    bool m_showReferences = false;
};

} // namespace b2op::ui
