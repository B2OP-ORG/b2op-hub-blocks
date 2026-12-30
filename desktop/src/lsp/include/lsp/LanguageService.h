#pragma once

#include "base/MainQueue.h"
#include "base/Result.h"
#include "base/ToolLocator.h"
#include "lsp/Client.h"
#include "lsp/Protocol.h"
#include "lsp/Stubs.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace b2op::lsp
{

/// The language server for all open projects: finds it, keeps it running, tells it about the
/// projects' Python files and asks it questions. Belongs to the main thread.
///
/// Every Python file of every open project is open in the server, so diagnostics cover the
/// whole project and imports see text that is not saved yet. A file is opened there only once
/// it exists on disk: ty never notices a file that it was told about before it existed.
class LanguageService
{
  public:
    enum class Status
    {
        Off,      ///< not started
        Locating, ///< looking for the server and preparing the stubs
        Missing,  ///< no usable server; the editor works without one
        Starting,
        Ready,
        Waiting,  ///< it ended; it is started again soon
        Failed,   ///< it ended too often or could not start; restart() tries again
    };

    /// What starting needs; found on a thread of its own.
    struct Setup
    {
        ServerCommand command;
        StubLayout stubs;
        std::string version;
    };

    struct Needs
    {
        base::MainQueue& queue;
        /// Runs on a thread of its own: finds the server and prepares the stubs.
        std::function<base::Result<Setup>()> setup;
        /// Folder for per-project files (remote.pyi).
        std::filesystem::path cache;
        RestartPolicy restart;
        /// When something changed that the GUI shows: status, diagnostics.
        std::function<void()> onChange;
    };

    explicit LanguageService(Needs needs);
    ~LanguageService();
    LanguageService(const LanguageService&) = delete;
    LanguageService& operator=(const LanguageService&) = delete;

    /// Finds and starts the server. Again after Missing or Failed.
    void start();
    void restart();
    void stop();

    using Clock = std::chrono::steady_clock;
    /// Asks for diagnostics when it is time. Call it when nextWake() has come.
    void tick(Clock::time_point now = Clock::now());
    std::optional<Clock::time_point> nextWake() const { return m_pullDue; }

    Status status() const { return m_status; }
    /// Why it is missing or failed.
    const std::optional<base::Error>& problem() const { return m_problem; }
    /// e.g. "ty 1.3.0"
    std::string serverName() const;

    // ── Projects and files ───────────────────────────────────────────────────────────────

    /// The open projects' folders. Files outside them are closed.
    void setFolders(const std::vector<std::filesystem::path>& folders);
    /// The text of a Python file of a project. `onDisk`: it exists on disk (any content).
    void setFile(const std::filesystem::path& file, std::string_view text, bool onDisk);
    /// A file to ask about only, such as code in the documentation: without diagnostics. It has to
    /// exist on disk, in one of the folders.
    void setExample(const std::filesystem::path& file, std::string_view text);
    /// New text of a known file, e.g. straight from its editor before asking for completion.
    void setText(const std::filesystem::path& file, std::string_view text);
    /// The file is gone from the project (deleted or renamed away).
    void removeFile(const std::filesystem::path& file);
    /// Files known now; others are removed. Same as setFile/removeFile for each.
    struct File
    {
        std::filesystem::path path;
        std::string_view text;
        bool onDisk = false;
    };
    void syncFiles(const std::filesystem::path& folder, const std::vector<File>& files);
    /// Controls of the project's remote controller: `remote.<name>` completes. `base` is the
    /// firmware's remote.pyi.
    void setRemoteControls(const std::filesystem::path& folder, std::string_view base,
                           const std::vector<RemoteControl>& controls);

    /// The text the server has of a file, or null.
    const std::string* text(const std::filesystem::path& file) const;
    /// Changes with every change of a file's text: answers for an older one are dropped.
    int version(const std::filesystem::path& file) const;

    // ── Results ──────────────────────────────────────────────────────────────────────────

    const std::map<std::filesystem::path, std::vector<Diagnostic>>& diagnostics() const { return m_diagnostics; }
    /// Counts changes of diagnostics().
    unsigned diagnosticsRevision() const { return m_diagnosticsRevision; }
    const SemanticLegend& semanticLegend() const { return m_legend; }
    std::vector<std::string> completionTriggers() const;
    std::vector<std::string> signatureTriggers() const;
    bool supports(std::string_view capability) const;

    template <class T>
    using Reply = std::function<void(T)>;
    /// Each returns a request id for cancel(), or 0 when nothing was asked. A reply comes only if
    /// the file did not change meanwhile; on errors it comes empty.
    int complete(const std::filesystem::path& file, Position at, Reply<CompletionList> reply, std::string trigger = {});
    int resolve(const std::filesystem::path& file, const CompletionItem& item, Reply<CompletionItem> reply);
    int hover(const std::filesystem::path& file, Position at, Reply<std::optional<Hover>> reply);
    int signatureHelp(const std::filesystem::path& file, Position at, Reply<std::optional<SignatureHelp>> reply);
    int definition(const std::filesystem::path& file, Position at, Reply<std::vector<Location>> reply);
    int references(const std::filesystem::path& file, Position at, Reply<std::vector<Location>> reply);
    int rename(const std::filesystem::path& file, Position at, std::string newName,
               Reply<base::Result<WorkspaceEdit>> reply);
    int symbols(const std::filesystem::path& file, Reply<std::vector<Symbol>> reply);
    int semanticTokens(const std::filesystem::path& file, Reply<std::vector<SemanticToken>> reply);
    void cancel(int id);

  private:
    struct Document
    {
        std::string text;
        int version = 1;
        bool onDisk = false;
        /// Told to the server (didOpen).
        bool open = false;
        /// See setExample().
        bool isExample = false;
    };

    void setStatus(Status status);
    /// Diagnostics are asked for (pull) a moment after the last change: a change in one file
    /// can change those of others.
    void schedulePull(std::chrono::milliseconds delay = std::chrono::milliseconds(250));
    void pullDiagnostics();
    void storeDiagnostics(const std::filesystem::path& file, std::vector<Diagnostic> list);
    void createClient(Setup setup);
    void openAll();
    void openDocument(const std::filesystem::path& file, Document& document);
    void closeDocument(const std::filesystem::path& file, Document& document);
    void sendChange(const std::filesystem::path& file, Document& document, const std::string& before);
    Json onRequest(const std::string& method, const Json& params);
    void onNotification(const std::string& method, const Json& params);
    Json configurationFor(const Json& item) const;
    std::filesystem::path folderOf(const std::filesystem::path& file) const;
    Json workspaceFolders() const;
    template <class T, class F>
    int ask(const std::filesystem::path& file, const std::string& method, Json params, Reply<T> reply, F parse);

    Needs m_needs;
    Status m_status = Status::Off;
    std::optional<base::Error> m_problem;
    std::optional<Setup> m_setup;
    std::unique_ptr<Client> m_client;
    std::jthread m_setupThread;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    Encoding m_encoding = Encoding::Utf16;
    bool m_incremental = false;
    bool m_pull = false;
    std::optional<Clock::time_point> m_pullDue;
    std::map<std::filesystem::path, int> m_pulling;

    std::vector<std::filesystem::path> m_folders;
    std::map<std::filesystem::path, std::filesystem::path> m_overlays;
    std::map<std::filesystem::path, Document> m_documents;
    std::map<std::filesystem::path, std::vector<Diagnostic>> m_diagnostics;
    unsigned m_diagnosticsRevision = 0;
    SemanticLegend m_legend;
};

} // namespace b2op::lsp
