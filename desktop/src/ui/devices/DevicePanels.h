#pragma once

#include "ConsoleView.h"
#include "DeviceUi.h"
#include "HubFileSteps.h"
#include "ui/Widgets.h"

#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace b2op::ui
{

/// The dialog that lists USB ports and hubs nearby.
class ConnectDialog
{
  public:
    explicit ConnectDialog(DeviceUi& ui) : m_ui(ui) {}
    void open();

  private:
    bool draw();
    void drawDevices();
    void drawGroup(const char* title, device::LinkKind link, const std::vector<device::DeviceManager::Found>& found,
                   const std::string& note, bool busy);

    DeviceUi& m_ui;
    bool m_open = false;
    /// "Check setup" was pressed: the dialog makes room for that page.
    bool m_toSetup = false;
    std::string m_query;
    std::string m_connectingTo;
};

/// Connected hubs, and those seen before.
class DevicesPanel final : public Panel
{
  public:
    explicit DevicesPanel(DeviceUi& ui) : m_ui(ui) {}
    std::string id() const override { return "devices"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Secondary; }
    void draw() override;

  private:
    void drawSession(const device::Session& session);
    void drawKnown(const device::KnownDevice& known);

    DeviceUi& m_ui;
};

/// What programs print, and a line for Python.
class ConsolePanel final : public Panel
{
  public:
    explicit ConsolePanel(DeviceUi& ui) : m_ui(ui), m_view(ui.manager.console()) {}
    std::string id() const override { return "console"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Panel; }
    void draw() override;

  private:
    void drawToolbar();
    void drawInput();
    void submit(device::Session& session);
    static int editCallback(ImGuiInputTextCallbackData* data);

    DeviceUi& m_ui;
    ConsoleView m_view;
    bool m_search = false;
    bool m_focusSearch = false;
    std::string m_query;

    std::string m_input;
    bool m_focusInput = false;
    /// Newest last.
    std::vector<std::string> m_history;
    /// Position in the history; its size stands for the line that is being written.
    std::size_t m_browsing = 0;
    std::string m_draft;
    /// Snippet that is running, and where.
    std::optional<std::stop_source> m_running;
    std::string m_runningOn;
};

/// Live values of one hub.
class InspectorPanel final : public Panel
{
  public:
    explicit InspectorPanel(DeviceUi& ui) : m_ui(ui) {}
    std::string id() const override { return "inspector"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Secondary; }
    void draw() override;
    void hidden() override;

  private:
    DeviceUi& m_ui;
    /// The hub reports its state as long as this exists.
    std::shared_ptr<const void> m_watch;
    std::string m_watched;
};

/// The files on one hub, and its trash.
class DeviceFilesPanel final : public Panel
{
  public:
    explicit DeviceFilesPanel(DeviceUi& ui) : m_ui(ui) {}
    std::string id() const override { return "deviceFiles"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Secondary; }
    std::string joins() const override { return "devices"; }
    void draw() override;
    std::shared_ptr<undo::Scope> undoScope() override;

  private:
    /// Names of operations in the catalogs: "deviceFiles.failed.<op>".
    enum class Operation
    {
        Rename,
        Copy,
        Move,
        Delete,
        Download,
        Upload,
        CreateFolder,
        Restore,
    };
    using Done = std::function<void(const base::Result<>& result)>;

    device::Session* session() const { return m_ui.manager.find(m_key); }
    /// Programs use the files too, so nothing is changed while one runs.
    bool mayChange() const;
    void show(device::Session& session);
    void openFolder(std::string folder);
    void refresh();
    void drawToolbar(const device::Session& session);
    void drawTrashToolbar(const device::Session& session);
    void drawEntries();
    void drawTrash();
    void drawMenus();
    void drawTrashMenu();
    void openEntry(const device::DirEntry& entry);

    void view(const std::string& name);
    void download(const std::string& name);
    void upload();
    void copyOrMove(const std::string& name, bool copy);
    void renameTo(const std::string& name, const std::string& newName);
    void moveInto(const std::string& name, const std::string& folder);
    void remove(const device::DirEntry& entry, bool forGood);
    /// Asks first. `body` if there is more to say than that it cannot be undone.
    void removeForGood(const device::DirEntry& entry, std::string body = {});
    void restore(const device::TrashItem& item);
    void restoreTo(const device::TrashItem& item, const std::string& body);
    void removeFromTrash(const device::TrashItem& item);
    void emptyTrash();
    /// What is wrong with a path the user has typed, or nothing.
    std::function<std::string(const std::string&)> pathCheck() const;
    void createFolder();
    /// Reads a file with progress and hands it over.
    void read(const std::string& name, std::function<void(std::string content)> done);
    /// Runs a change on the hub, reports an error, and shows the folder anew.
    void change(Operation operation, std::function<base::Result<>(device::HubClient&, const std::stop_token&)> work,
                std::shared_ptr<Progress> progress = {}, std::function<void()> done = {});
    /// Lets a step do its work for the first time and adds it to the undo history. `title` is
    /// for its progress, which appears when it takes some time, or at once. An error is
    /// reported, unless `failed` takes care of it.
    void begin(Operation operation, const std::shared_ptr<HubFileStep>& step, const std::string& title,
               bool showAtOnce = false, std::function<void()> done = {},
               std::function<bool(const base::Error&)> failed = {});
    /// How steps are undone and made again on this hub.
    HubFileStep::Perform performer() const;
    void perform(const std::string& key, const std::shared_ptr<HubFileStep>& step, undo::Direction direction,
                 const undo::Step::Finish& finish);
    void runStep(device::Session& session, const std::shared_ptr<HubFileStep>& step, undo::Direction direction,
                 const std::string& title, bool showAtOnce, Done done);
    void report(Operation operation, const base::Error& error, const std::string& key);
    /// Progress for the user from a function that runs on another thread.
    device::HubClient::Progress reporter(const std::shared_ptr<Progress>& progress) const;

    DeviceUi& m_ui;
    std::string m_key;
    /// "/" or "/sd": above it there is nothing to see.
    std::string m_top;
    std::string m_folder;
    std::vector<device::DirEntry> m_entries;
    /// Shows the trash instead of the folder.
    bool m_inTrash = false;
    /// The newest first.
    std::vector<device::TrashItem> m_trash;
    std::optional<base::Error> m_error;
    bool m_loading = false;
    /// Counts requests for a folder, to ignore the answer to an older one.
    int m_request = 0;
    TreeView m_tree;
    TreeView m_trashTree;
    std::string m_menuEntry;
    bool m_openEntryMenu = false;
};

} // namespace b2op::ui
