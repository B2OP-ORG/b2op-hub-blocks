#pragma once

#include "ProjectSearch.h"
#include "base/MainQueue.h"
#include "base/Paths.h"
#include "lsp/LanguageService.h"
#include "project/Workbench.h"
#include "settings/Schema.h"
#include "settings/Settings.h"
#include "ui/EditorHost.h"
#include "ui/Notices.h"
#include "ui/Panels.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace b2op::ui
{

class CodeEditor;
class DocsUi;
class ProjectUi;

/// A place in a file, for navigation.
struct SourceLocation
{
    std::filesystem::path file;
    lsp::Range range;
};

/// The language server for the GUI: keeps it informed about the open projects, and takes the
/// GUI to places it names. Owned by MainUi; editors, panels and commands use it.
class LanguageUi
{
  public:
    struct Needs
    {
        project::Workbench& bench;
        base::MainQueue& queue;
        settings::Settings& settings;
        const base::Paths& paths;
        Notices& notices;
        EditorHost& editors;
        PanelRegistry& panels;
        /// For tests: the server to start, instead of looking for ty.
        std::function<base::Result<lsp::LanguageService::Setup>()> setup;
    };
    explicit LanguageUi(Needs needs);
    ~LanguageUi();
    LanguageUi(const LanguageUi&) = delete;
    LanguageUi& operator=(const LanguageUi&) = delete;

    void setProjectUi(ProjectUi* projects) { m_projects = projects; }
    /// The documentation, for help on names. Null in tests without it.
    void setDocs(DocsUi* docs) { m_docs = docs; }
    DocsUi* docs() const { return m_docs; }
    lsp::LanguageService& service() { return *m_service; }
    const lsp::LanguageService& service() const { return *m_service; }
    project::Workbench& bench() { return m_needs.bench; }
    const settings::Settings& settings() const { return m_needs.settings; }

    /// Starts the server the first time a Python file is shown.
    void ensureStarted();

    /// Code of the documentation, to ask the server about. Starts the server too, but says
    /// nothing when there is none. The file it has there; empty when it cannot be written.
    std::filesystem::path addSnippet(const std::string& source);
    /// Once for each addSnippet().
    void removeSnippet(const std::filesystem::path& file);
    void restart();
    /// Once per frame: tells the server about changed files.
    void update();
    void tick(std::chrono::steady_clock::time_point now);
    std::optional<std::chrono::steady_clock::time_point> nextWake() const;

    /// Path on disk of a project's file, and back.
    std::filesystem::path pathOf(int project, const std::string& file) const;
    /// (project, path in it) of a file on disk; project 0 when it is in none.
    std::pair<int, std::string> fileOf(const std::filesystem::path& file) const;
    /// Lines of the file's text that are left out in the editor (blocks and scene headers).
    std::size_t hiddenLines(const std::filesystem::path& file) const;

    /// Shows a place: a project's file in its editor, other files (stubs) read-only.
    void reveal(const SourceLocation& location);
    /// Applies a rename or other edits; the editor of `editorFile` gets its part as one change
    /// that can be undone.
    void applyEdit(const lsp::WorkspaceEdit& edit);
    /// Editors register so that edits and navigation reach them.
    void addEditor(const std::filesystem::path& file, CodeEditor* editor);
    void removeEditor(CodeEditor* editor);
    CodeEditor* editorOf(const std::filesystem::path& file) const;

    /// The file of the editor used last, for the outline; empty when none is open.
    const std::filesystem::path& activeFile() const { return m_activeFile; }
    void setActiveFile(const std::filesystem::path& file) { m_activeFile = file; }

    /// References found last, for the search panel.
    struct References
    {
        std::string title;
        std::vector<lsp::Location> locations;
        unsigned revision = 0;
    };
    const References& references() const { return m_references; }
    void showReferences(std::string title, std::vector<lsp::Location> locations);

    /// The search of the search panel. While the panel is open, it follows the files and the
    /// editors highlight its matches.
    ProjectSearch& search() { return m_search; }

    void notify(NoticeKind kind, std::string text) { m_needs.notices.show(kind, std::move(text)); }

    /// A text for the status of the server, and whether it is a problem.
    std::string statusText() const;
    bool statusIsProblem() const;

  private:
    void start();
    std::filesystem::path snippetFolder() const;
    void syncProjects();
    /// The controls of the controllers among `files`, for the Python in `folder`.
    void syncRemote(const std::filesystem::path& folder, const std::vector<project::ProjectFile>& files);
    /// The scenes and the controller of the guides' pictures, which their code uses.
    void prepareSnippetFolder();
    void onServiceChange();
    void updateSearch();
    void updateActiveFile();

    Needs m_needs;
    ProjectUi* m_projects = nullptr;
    DocsUi* m_docs = nullptr;
    std::unique_ptr<lsp::LanguageService> m_service;
    bool m_started = false;
    bool m_noticeShown = false;
    /// Only the documentation needs the server so far.
    bool m_quiet = false;
    /// How often each is shown.
    std::map<std::filesystem::path, int> m_snippets;
    bool m_hasSnippets = false;
    /// What the server was told last, by project: the revision, and whether it was still unsaved.
    std::map<int, std::pair<unsigned, bool>> m_synced;
    /// The firmware's remote.pyi, read once; empty when there is none.
    std::optional<std::string> m_remoteBase;
    std::map<int, std::filesystem::path> m_folders;
    /// Files seen on disk.
    std::set<std::filesystem::path> m_onDisk;
    std::multimap<std::filesystem::path, CodeEditor*> m_editors;
    std::filesystem::path m_activeFile;
    References m_references;
    ProjectSearch m_search{*this};
    /// Search revision that the editors show; 0 for none.
    unsigned m_highlighted = 0;
    bool m_editorsChanged = false;
};

} // namespace b2op::ui
