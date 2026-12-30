#pragma once

#include "scene/Images.h"

#include "blocks/Codegen.h"

#include "base/MainQueue.h"
#include "device/DeviceManager.h"
#include "project/Workbench.h"
#include "run/Runner.h"
#include "settings/Settings.h"
#include "ui/Dialogs.h"
#include "ui/EditorHost.h"
#include "ui/FilePicker.h"
#include "ui/Notices.h"
#include "ui/Panels.h"

#include <imgui.h>

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace b2op::live
{
class TrustStore;
} // namespace b2op::live

namespace b2op::remote
{
class InputStore;
class Sessions;
} // namespace b2op::remote

namespace b2op::ui
{

class DocsUi;
class LanguageUi;

/// What the panels and editors for projects share, and what they do. Owned by MainUi.
class ProjectUi
{
  public:
    struct Needs
    {
        project::Workbench& bench;
        run::Runner& runner;
        run::UploadRecords& records;
        device::DeviceManager& devices;
        /// The remote controller of each hub while programs run.
        remote::Sessions& remote;
        /// Projects that may run live without asking.
        live::TrustStore& trust;
        base::MainQueue& queue;
        settings::Settings& settings;
        Dialogs& dialogs;
        Notices& notices;
        FilePicker& picker;
        EditorHost& editors;
        PanelRegistry& panels;
        /// Where the scene editor keeps its arrangement and what is hidden or locked in it.
        std::filesystem::path sceneState;
        /// Where the remote controller editor keeps its arrangement.
        std::filesystem::path remoteState;
        /// Where the keys and gamepad inputs of remote controllers are kept.
        std::filesystem::path remoteInputs;
    };
    explicit ProjectUi(Needs needs);
    ~ProjectUi();

    project::Workbench& bench() { return m_needs.bench; }
    base::MainQueue& queue() { return m_needs.queue; }
    /// Switches a file between Python and blocks (asks first when something would change).
    void switchFileMode(int project, const std::string& path);
    /// A switch is being worked out.
    bool switchingMode() const;
    run::Runner& runner() { return m_needs.runner; }
    class SceneEditorState& sceneState();
    /// The remote controller editor's arrangement.
    class SceneEditorState& remoteState();
    /// Keys and gamepad inputs assigned to remote controls, by layout.
    remote::InputStore& remoteInputs();
    device::DeviceManager& devices() { return m_needs.devices; }
    remote::Sessions& remoteSessions() { return m_needs.remote; }
    Dialogs& dialogs() { return m_needs.dialogs; }
    Notices& notices() { return m_needs.notices; }
    const settings::Settings& settings() const { return m_needs.settings; }
    settings::Settings& editableSettings() { return m_needs.settings; }
    /// The language server, for the code editors.
    LanguageUi& language() { return *m_language; }
    void setLanguage(LanguageUi* language) { m_language = language; }
    /// The documentation, for help in the editors.
    DocsUi& docs() { return *m_docs; }
    void setDocs(DocsUi* docs) { m_docs = docs; }

    /// The project of the active editor, else the one chosen last. 0 for none.
    int activeProject() const;
    void setActiveProject(int id);

    // ── Projects ─────────────────────────────────────────────────────────────────────────

    /// Reads a folder, asks what needs asking (version, lock), opens it and shows its main.py.
    void openFolder(const std::filesystem::path& folder, std::function<void(int id)> opened = {});
    /// Opens the projects that were open last time.
    void reopenLast();
    void closeProject(int id);
    void newProject(const std::filesystem::path& workspace, project::FileMode kind = project::FileMode::Blocks);
    void pickProjectFolder();
    void pickWorkspace();
    /// New projects go there from now on; the setting changes with it.
    void makeDefaultWorkspace(const std::filesystem::path& workspace);
    void importZip(const std::filesystem::path& workspace);
    void exportZip(int id);
    void openFromHub();
    /// A new project from an example, in a workspace of the user's choice.
    void createFrom(const std::string& title, std::vector<project::NewFile> files);
    void renameProject(const std::filesystem::path& folder);
    void duplicateProject(const std::filesystem::path& folder);
    void copyOrMove(const std::filesystem::path& folder, const std::filesystem::path& workspace, bool copy);
    /// To the trash, or for good after a question.
    void deleteProject(const std::filesystem::path& folder, bool forGood);

    // ── Files ────────────────────────────────────────────────────────────────────────────

    void openFile(int project, const std::string& path, bool takeFocus = true);
    void newFile(int project, const std::string& folder, project::FileMode kind);
    /// Adds a Python file with this content at the top of a project, under a free name, and
    /// opens it. False if the project cannot take it.
    bool newFileWith(int project, const std::string& name, std::string content);
    /// A scene's (or one of its widgets') old and new name.
    struct SceneRename
    {
        std::string oldModule;
        std::optional<std::string> oldWidget;
        std::string newModule;
        std::optional<std::string> newWidget;
    };
    /// Renames a scene or widget: `rename` does it. When other files use the old name, a
    /// dialog lists them first; block files that are ticked get the new name.
    void renameSceneWithUses(int project, const std::string& scenePath, SceneRename names, std::function<void()> rename);
    /// A change of scene images (upload, new size, crop): `change` edits the project, reading
    /// originals and adding new ones, which are stored with the next save. A failure is shown.
    bool changeImages(int project, const std::function<base::Result<>(project::Project&, const scene::Originals&, scene::NewOriginals&)>& change,
                      const std::string& failedTitle);
    /// Asks for a picture file (PNG, JPEG, GIF, BMP) and gives its path and bytes.
    void pickImage(std::function<void(const std::filesystem::path& file, std::string bytes)> picked);
    /// Files dropped from the system onto the window go to `handler` instead, when it was set in
    /// the last frame and they are all pictures (the scene editor's stage claims them).
    void claimImageDrop(std::function<void(const std::vector<std::filesystem::path>&)> handler);
    /// Asks for a name and adds an empty scene `<name>.py` (src/ui/scene/actions.ts newSceneFlow()).
    void newScene(int project, const std::string& folder, bool open);
    /// "Create remote name…" from the blocks: asks for a widget kind and a name and adds that
    /// widget to the project's remote controller (made when there is none), so the name is
    /// defined everywhere (src/ui/remote/actions.ts createRemoteNameFlow()).
    void createRemoteName(int project);
    void newFolder(int project, const std::string& folder);
    void renameEntry(int project, const std::string& path, const std::string& newPath, bool folder);
    /// The same without asking about the uses of a scene.
    void renameEntryNow(int project, const std::string& path, const std::string& newPath, bool folder);
    /// To the trash, or for good after a question.
    void deleteEntry(int project, const std::string& path, bool folder, bool forGood);
    void duplicateFile(int project, const std::string& path);
    /// Files from the computer into a folder of the project. Asks before replacing.
    void importFiles(int project, const std::string& folder, const std::vector<std::filesystem::path>& files);
    /// The same with files that were read already.
    void addFiles(int project, const std::vector<project::NewFile>& files);
    void pickFilesToImport(int project, const std::string& folder);

    /// Where an open file is shown: its document id, or empty.
    std::string documentOf(int project, const std::string& path) const;
    /// For documents: their file was renamed or is gone.
    void forgetDocument(const std::string& documentId);

    /// Once per frame: closes editors of files that are gone, and of closed projects; makes the
    /// Python of blocks files again when the scenes or remote names they use changed.
    void update();
    /// What the block code generator knows from a project's other files (scenes, remote names).
    const blocks::CodegenContext& codegenContext(int project);
    /// Files dropped from the system's file manager onto the window.
    void dropped(const std::vector<std::filesystem::path>& paths);

    /// Text for a problem reported by the project module.
    static std::string explain(const project::Problem& problem);

    /// Where files dropped onto the window go: a project and a folder in it. Set by the
    /// explorer.
    std::function<std::pair<int, std::string>()> dropTarget;

  private:
    void adopt(const std::shared_ptr<project::Workbench::Opening>& opening, bool readOnly, bool migrate,
               const std::function<void(int)>& opened);
    void askConflict(const project::Workbench::Conflict& conflict);
    void wireRunner();
    void error(const std::string& title, const base::Error& error);
    /// Deletes for good if the user says yes.
    void askNoTrash(const std::string& name, std::function<void()> deleteForGood);
    void moveDocuments(int project, const std::function<std::string(const std::string&)>& move);
    void showTransfers();
    /// Blocks files of a project whose Python depends on scenes and remote names: made again
    /// when those changed, also the files no editor shows.
    void regeneratePrograms();
    /// The workspace for something new: the only one, or the user's choice.
    void pickWorkspaceFor(const std::string& title, std::function<void(std::filesystem::path)> chosen);

    Needs m_needs;
    LanguageUi* m_language = nullptr;
    DocsUi* m_docs = nullptr;
    int m_activeProject = 0;
    /// (project, path) → document id.
    std::map<std::pair<int, std::string>, std::string> m_documents;
    int m_nextDocument = 1;
    /// Progress of transfers, by device.
    std::map<std::string, std::shared_ptr<Progress>> m_transfers;
    std::shared_ptr<ProjectUi*> m_self = std::make_shared<ProjectUi*>(this);
    struct Programs
    {
        unsigned revision = 0;
        blocks::CodegenContext context;
        /// The context the project's blocks files were last made with.
        std::optional<blocks::CodegenContext> generated;
    };
    std::map<int, Programs> m_programs;
    std::unique_ptr<class ModeSwitch> m_modeSwitch;
    std::unique_ptr<class SceneEditorState> m_sceneState;
    std::unique_ptr<class SceneEditorState> m_remoteState;
    std::unique_ptr<remote::InputStore> m_remoteInputs;
    std::function<void(const std::vector<std::filesystem::path>&)> m_imageDrop;
    int m_imageDropFrame = -10;
};

/// Icon and colour of a kind of file, as in the web app's src/ui/sidebar/fileKind.ts.
const char* kindIcon(project::FileKind kind);
ImU32 kindColour(project::FileKind kind);

} // namespace b2op::ui
