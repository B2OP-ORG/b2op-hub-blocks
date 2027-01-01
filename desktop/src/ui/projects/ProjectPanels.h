#pragma once

#include "ProjectUi.h"
#include "ui/Panels.h"
#include "ui/Widgets.h"

#include <filesystem>
#include <set>
#include <string>

namespace b2op::ui
{

/// The files of every open project, as a tree.
class ExplorerPanel final : public Panel
{
  public:
    explicit ExplorerPanel(ProjectUi& ui);
    std::string id() const override { return "explorer"; }
    std::shared_ptr<undo::Scope> undoScope() override { return m_ui.bench().fileActions(); }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Primary; }
    void draw() override;

  private:
    struct Entry
    {
        int project = 0;
        std::string path;
        bool folder = false;
        bool root = false;
    };
    static Entry parse(const std::string& rowId);
    /// The Delete items of a menu.
    void drawDeleteItems(int project, const std::string& path, bool folder);
    void drawProjectMenu(int project);
    void drawFolderItems(int project, const std::string& folder);
    void drawFileMenu(int project, const std::string& path);
    void bindFile(int project, const std::string& path);

    ProjectUi& m_ui;
    TreeView m_tree;
    /// Row ids of closed folders and projects.
    std::set<std::string> m_closed;
    std::string m_menuRow;
    bool m_openMenu = false;
};

/// Workspaces and the projects in them, and those opened lately.
class ProjectsPanel final : public Panel
{
  public:
    explicit ProjectsPanel(ProjectUi& ui) : m_ui(ui) {}
    std::string id() const override { return "projects"; }
    std::shared_ptr<undo::Scope> undoScope() override { return m_ui.bench().projectActions(); }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Primary; }
    void draw() override;

  private:
    void drawWorkspace(const std::filesystem::path& workspace);
    void drawProject(const std::filesystem::path& folder, const std::string& title, const std::string& version,
                     const std::string& detail);
    void drawProjectMenu(const std::filesystem::path& folder);

    ProjectUi& m_ui;
    std::set<std::string> m_closed;
    std::string m_menuFolder;
    std::string m_menuWorkspace;
    /// 1: the menu of m_menuFolder, 2: of m_menuWorkspace.
    int m_openMenu = 0;
    int m_refresh = 0;
};

/// Which hub runs which file, the project's board and the boards per file.
void showHubsDialog(ProjectUi& ui, int project);

/// What the start page offers besides projects.
struct StartActions
{
    std::function<void()> examples;
    std::function<void()> gettingStarted;
    std::function<void()> connect;
    std::function<void()> checkSetup;
};
/// The start page in the middle while no file is open: new, open, recent projects, first steps.
void drawStartPage(ProjectUi& ui, unsigned dockNode, const StartActions& actions);

} // namespace b2op::ui
