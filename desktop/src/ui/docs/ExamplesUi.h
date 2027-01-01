#pragma once

#include "base/Background.h"
#include "base/MainQueue.h"
#include "base/Result.h"
#include "device/DeviceManager.h"
#include "docs/Examples.h"
#include "lsp/Protocol.h"
#include "project/Workbench.h"
#include "run/Runner.h"
#include "ui/EditorHost.h"
#include "ui/Panels.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace b2op::ui
{

class CodeEditor;
class DocsUi;
class EditorAssist;
class ProjectUi;

/// The example programs and what can be done with them. Owned by MainUi.
class ExamplesUi
{
  public:
    struct Needs
    {
        /// The folder with the examples.
        std::filesystem::path folder;
        base::MainQueue& queue;
        device::DeviceManager& devices;
        run::Runner& runner;
        ProjectUi& projects;
        EditorHost& editors;
        DocsUi& docs;
    };
    explicit ExamplesUi(Needs needs) : m_needs(std::move(needs)) {}

    /// Null while they are read (from the first call on), or when they cannot be.
    const std::vector<docs::Example>* examples();
    const docs::Example* find(const std::string& id);
    /// Says why there are none yet.
    void drawMissing();

    /// Shows an example read-only, in the tab of the one before.
    void open(const std::string& id, bool takeFocus = true);
    /// The example in that tab, or empty.
    std::string shown() const;
    /// Uploads it to the hub in use and starts it, without making a project.
    void run(const docs::Example& example);
    bool canRun() const;
    /// Shows a line (from 1) of the example that runs in this temporary project, for an error's
    /// place in the console. False: it is not from an example, or has no such file.
    bool openSource(const project::OpenProject& project, const std::string& file, int line);
    void createProject(const docs::Example& example);
    void addTo(const docs::Example& example, int project);
    void copy(const docs::Example& example);
    /// The project that takes files now, or 0.
    int targetProject() const;
    /// What the example uses and the hub in use does not have, for the user: "screen, audio".
    /// Empty when nothing is missing or no hub is connected.
    std::string missing(const docs::Example& example) const;
    /// Menu items for everything above.
    void drawMenu(const docs::Example& example);

    ProjectUi& projects() { return m_needs.projects; }
    DocsUi& docs() { return m_needs.docs; }

  private:
    static std::vector<project::NewFile> filesOf(const docs::Example& example);

    Needs m_needs;
    bool m_asked = false;
    std::optional<base::Result<std::vector<docs::Example>>> m_examples;
    std::shared_ptr<ExamplesUi*> m_self = std::make_shared<ExamplesUi*>(this);
    base::BackgroundThread m_thread; // last: it ends first
};

/// An example, read-only, with what can be done with it above.
class ExampleDocument final : public Document
{
  public:
    static constexpr const char* kId = "example";

    ExampleDocument(ExamplesUi& ui, std::string example);
    ~ExampleDocument() override;
    std::string id() const override { return kId; }
    std::string title() const override;
    const char* icon() const override;
    bool isModified() const override { return false; }
    bool help() override;
    void draw() override;

    const std::string& example() const { return m_example; }
    void show(std::string example);
    /// Shows a file of the example with this place selected.
    void reveal(std::size_t file, lsp::Position position);
    CodeEditor& editor() { return *m_editor; }

  private:
    void showFile(const docs::Example& example, std::size_t index);

    ExamplesUi& m_ui;
    std::string m_example;
    /// Index of the file that the editor shows; nothing: none yet.
    std::optional<std::size_t> m_file;
    std::unique_ptr<CodeEditor> m_editor;
};

/// The list of the examples.
class ExamplesPanel final : public Panel
{
  public:
    explicit ExamplesPanel(ExamplesUi& ui) : m_ui(ui) {}
    std::string id() const override { return "examples"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Primary; }
    void draw() override;

  private:
    ExamplesUi& m_ui;
    std::string m_query;
    std::string m_menuExample;
};

} // namespace b2op::ui
