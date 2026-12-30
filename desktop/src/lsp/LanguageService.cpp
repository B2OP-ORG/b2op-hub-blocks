#include "lsp/LanguageService.h"

#include "base/BuildInfo.h"
#include "base/Files.h"
#include "base/ErrorKeys.h"
#include "base/Log.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "lsp/ErrorKeys.h"

#include <fmt/format.h>

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace b2op::lsp
{

namespace fs = std::filesystem;

namespace
{

Json clientCapabilities()
{
    const Json markup = Json::array({"markdown", "plaintext"});
    return {
        {"general", {{"positionEncodings", Json::array({"utf-8", "utf-16"})}}},
        {"workspace",
         {{"configuration", true},
          {"workspaceFolders", true},
          {"didChangeConfiguration", {{"dynamicRegistration", true}}},
          {"didChangeWatchedFiles", {{"dynamicRegistration", true}, {"relativePatternSupport", true}}},
          {"workspaceEdit", {{"documentChanges", false}}},
          {"diagnostics", {{"refreshSupport", true}}},
          {"semanticTokens", {{"refreshSupport", false}}}}},
        {"textDocument",
         {{"synchronization", {{"didSave", false}, {"dynamicRegistration", false}}},
          {"completion",
           {{"completionItem",
             {{"snippetSupport", false},
              {"documentationFormat", markup},
              {"deprecatedSupport", true},
              {"labelDetailsSupport", true},
              {"insertReplaceSupport", false},
              {"tagSupport", {{"valueSet", Json::array({1})}}},
              {"resolveSupport", {{"properties", Json::array({"documentation", "detail", "additionalTextEdits"})}}}}},
            {"contextSupport", true}}},
          {"hover", {{"contentFormat", markup}}},
          {"signatureHelp",
           {{"signatureInformation",
             {{"documentationFormat", markup},
              {"parameterInformation", {{"labelOffsetSupport", true}}},
              {"activeParameterSupport", true}}},
            {"contextSupport", true}}},
          {"definition", {{"linkSupport", true}}},
          {"references", Json::object()},
          {"rename", {{"prepareSupport", false}}},
          {"documentSymbol", {{"hierarchicalDocumentSymbolSupport", true}}},
          {"publishDiagnostics", {{"relatedInformation", false}, {"versionSupport", true}, {"tagSupport", {{"valueSet", Json::array({1, 2})}}}}},
          {"diagnostic", {{"dynamicRegistration", false}, {"relatedDocumentSupport", false}}},
          {"semanticTokens",
           {{"requests", {{"full", true}, {"range", false}}},
            {"tokenTypes", Json::array({"namespace", "type", "class", "enum", "interface", "struct", "typeParameter",
                                        "parameter", "variable", "property", "enumMember", "event", "function",
                                        "method", "macro", "keyword", "modifier", "comment", "string", "number",
                                        "regexp", "operator", "decorator", "selfParameter", "clsParameter",
                                        "builtinConstant"})},
            {"tokenModifiers", Json::array({"declaration", "definition", "readonly", "static", "deprecated",
                                            "abstract", "async", "modification", "documentation", "defaultLibrary"})},
            {"formats", Json::array({"relative"})},
            {"overlappingTokenSupport", false},
            {"multilineTokenSupport", false}}}}},
    };
}

std::vector<std::string> strings(const Json& value)
{
    std::vector<std::string> result;
    if (value.is_array())
    {
        for (const Json& v : value)
        {
            if (v.is_string())
                result.push_back(v.get<std::string>());
        }
    }
    return result;
}

long long processId()
{
#ifdef _WIN32
    return static_cast<long long>(GetCurrentProcessId());
#else
    return static_cast<long long>(getpid());
#endif
}

bool inside(const fs::path& file, const fs::path& folder)
{
    const fs::path relative = file.lexically_relative(folder);
    return !relative.empty() && *relative.begin() != "..";
}

} // namespace

LanguageService::LanguageService(Needs needs) : m_needs(std::move(needs)) {}

LanguageService::~LanguageService()
{
    m_needs.onChange = nullptr; // the owner is on its way out
    m_client.reset();
}

void LanguageService::setStatus(Status status)
{
    if (m_status == status)
        return;
    m_status = status;
    if (m_needs.onChange)
        m_needs.onChange();
}

std::string LanguageService::serverName() const
{
    if (!m_client)
        return {};
    const Json& info = m_client->serverInfo();
    const std::string name = info.value("name", std::string());
    // "1.3.0 (03388ac37 2026-12-07)": the number is enough.
    std::string version = m_setup && !m_setup->version.empty() ? m_setup->version : info.value("version", std::string());
    version = version.substr(0, version.find(' '));
    return version.empty() ? name : name + " " + version;
}

void LanguageService::start()
{
    if (m_status == Status::Locating || m_status == Status::Starting || m_status == Status::Ready ||
        m_status == Status::Waiting)
        return;
    m_problem.reset();
    if (m_setup)
    {
        createClient(*m_setup);
        return;
    }
    setStatus(Status::Locating);
    m_setupThread = std::jthread([this, weak = std::weak_ptr<bool>(m_alive), setup = m_needs.setup](std::stop_token) {
        base::Result<Setup> result = setup ? setup() : base::fail(base::errors::kToolNotFound, "", {{"tool", "ty"}});
        m_needs.queue.post([this, weak, result = std::move(result)]() mutable {
            if (!weak.lock())
                return;
            if (!result)
            {
                m_problem = result.error();
                base::log::warning("No language server: {} {}", result.error().key, result.error().detail);
                setStatus(Status::Missing);
                return;
            }
            m_setup = std::move(*result);
            createClient(*m_setup);
        });
    });
}

void LanguageService::restart()
{
    if (m_client && (m_status == Status::Ready || m_status == Status::Starting || m_status == Status::Failed))
    {
        m_client->restart();
        return;
    }
    m_setup.reset(); // look again: it may have been installed meanwhile
    stop();
    start();
}

void LanguageService::stop()
{
    m_client.reset();
    for (auto& [file, document] : m_documents)
        document.open = false;
    m_diagnostics.clear();
    ++m_diagnosticsRevision;
    setStatus(Status::Off);
}

void LanguageService::createClient(Setup setup)
{
    setStatus(Status::Starting);
    Json folders = workspaceFolders();
    Json params = {
        {"processId", processId()},
        {"clientInfo", {{"name", "B2OP Hub Editor"}, {"version", std::string(base::appVersion())}}},
        {"rootUri", m_folders.empty() ? Json() : Json(pathToUri(m_folders.front()))},
        {"workspaceFolders", folders},
        {"capabilities", clientCapabilities()},
    };
    m_client = std::make_unique<Client>(Client::Needs{
        .queue = m_needs.queue,
        .command = setup.command,
        .initializeParams = std::move(params),
        .restart = m_needs.restart,
        .onNotification = [this](const std::string& method, const Json& p) { onNotification(method, p); },
        .onRequest = [this](const std::string& method, const Json& p) { return onRequest(method, p); },
        .onReady = [this] { openAll(); },
        .onState =
            [this](Client::State state) {
                switch (state)
                {
                case Client::State::Stopped:
                    setStatus(Status::Off);
                    break;
                case Client::State::Starting:
                    setStatus(Status::Starting);
                    break;
                case Client::State::Running:
                    setStatus(Status::Ready);
                    break;
                case Client::State::Waiting:
                case Client::State::Failed:
                    for (auto& [file, document] : m_documents)
                        document.open = false;
                    if (m_client && m_client->lastError())
                        m_problem = m_client->lastError();
                    setStatus(state == Client::State::Waiting ? Status::Waiting : Status::Failed);
                    break;
                }
            },
        .onLog = [](std::string_view line) { base::log::debug("ty: {}", line); },
    });
    m_client->start();
}

Json LanguageService::workspaceFolders() const
{
    Json folders = Json::array();
    for (const fs::path& folder : m_folders)
        folders.push_back({{"uri", pathToUri(folder)}, {"name", base::pathToUtf8(folder.filename())}});
    return folders;
}

void LanguageService::openAll()
{
    const Json& caps = m_client->capabilities();
    m_encoding = encodingFromName(caps.value("positionEncoding", "utf-16")).value_or(Encoding::Utf16);
    const Json sync = caps.value("textDocumentSync", Json());
    const int kind = sync.is_number() ? sync.get<int>() : sync.is_object() ? sync.value("change", 1) : 1;
    m_incremental = kind == 2;
    m_legend = {};
    if (const auto provider = caps.find("semanticTokensProvider"); provider != caps.end() && provider->is_object())
    {
        const Json legend = provider->value("legend", Json::object());
        m_legend = {strings(legend.value("tokenTypes", Json())), strings(legend.value("tokenModifiers", Json()))};
    }
    m_pull = caps.contains("diagnosticProvider") && caps["diagnosticProvider"].is_object();
    m_pulling.clear();
    m_diagnostics.clear();
    ++m_diagnosticsRevision;
    for (auto& [file, document] : m_documents)
    {
        document.open = false;
        if (document.onDisk)
            openDocument(file, document);
    }
    schedulePull(std::chrono::milliseconds(0));
    if (m_needs.onChange)
        m_needs.onChange();
}

void LanguageService::openDocument(const fs::path& file, Document& document)
{
    if (!m_client || m_client->state() != Client::State::Running || document.open)
        return;
    document.open = true;
    schedulePull();
    m_client->notify("textDocument/didOpen", {{"textDocument",
                                               {{"uri", pathToUri(file)},
                                                {"languageId", "python"},
                                                {"version", document.version},
                                                {"text", document.text}}}});
}

void LanguageService::closeDocument(const fs::path& file, Document& document)
{
    if (!document.open)
        return;
    document.open = false;
    if (m_client)
        m_client->notify("textDocument/didClose", {{"textDocument", {{"uri", pathToUri(file)}}}});
}

void LanguageService::sendChange(const fs::path& file, Document& document, const std::string& before)
{
    if (!document.open || !m_client)
        return;
    Json change;
    if (m_incremental)
    {
        // One range: what lies between the common start and the common end.
        const std::string& after = document.text;
        std::size_t prefix = 0;
        const std::size_t shorter = std::min(before.size(), after.size());
        while (prefix < shorter && before[prefix] == after[prefix])
            ++prefix;
        // Not inside a UTF-8 sequence.
        while (prefix > 0 && (static_cast<unsigned char>(before[prefix]) & 0xC0) == 0x80)
            --prefix;
        std::size_t suffix = 0;
        while (suffix < shorter - prefix && before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
            ++suffix;
        while (suffix > 0 && before.size() - suffix < before.size() &&
               (static_cast<unsigned char>(before[before.size() - suffix]) & 0xC0) == 0x80)
            --suffix;
        const auto positionAt = [&](std::size_t offset) {
            const std::string_view head = std::string_view(before).substr(0, offset);
            const std::size_t line = static_cast<std::size_t>(std::ranges::count(head, '\n'));
            const std::size_t lineStart = head.rfind('\n') == std::string_view::npos ? 0 : head.rfind('\n') + 1;
            return Position{line, codePointCount(head.substr(lineStart))};
        };
        const Range range{positionAt(prefix), positionAt(before.size() - suffix)};
        change = {{"range", rangeToJson(range, before, m_encoding)},
                  {"text", after.substr(prefix, after.size() - suffix - prefix)}};
    }
    else
        change = {{"text", document.text}};
    schedulePull();
    m_client->notify("textDocument/didChange", {{"textDocument", {{"uri", pathToUri(file)}, {"version", document.version}}},
                                                {"contentChanges", Json::array({std::move(change)})}});
}

void LanguageService::setFolders(const std::vector<fs::path>& folders)
{
    std::vector<fs::path> sorted;
    for (const fs::path& f : folders)
        sorted.push_back(f.lexically_normal());
    std::ranges::sort(sorted);
    if (sorted == m_folders)
        return;
    Json added = Json::array();
    Json removed = Json::array();
    for (const fs::path& f : sorted)
    {
        if (!std::ranges::binary_search(m_folders, f))
            added.push_back({{"uri", pathToUri(f)}, {"name", base::pathToUtf8(f.filename())}});
    }
    for (const fs::path& f : m_folders)
    {
        if (!std::ranges::binary_search(sorted, f))
            removed.push_back({{"uri", pathToUri(f)}, {"name", base::pathToUtf8(f.filename())}});
    }
    m_folders = std::move(sorted);
    for (auto it = m_documents.begin(); it != m_documents.end();)
    {
        if (folderOf(it->first).empty())
        {
            closeDocument(it->first, it->second);
            m_diagnostics.erase(it->first);
            it = m_documents.erase(it);
        }
        else
            ++it;
    }
    if (m_client && m_client->state() == Client::State::Running)
    {
        m_client->notify("workspace/didChangeWorkspaceFolders", {{"event", {{"added", added}, {"removed", removed}}}});
    }
    ++m_diagnosticsRevision;
    if (m_needs.onChange)
        m_needs.onChange();
}

fs::path LanguageService::folderOf(const fs::path& file) const
{
    for (const fs::path& folder : m_folders)
    {
        if (inside(file, folder))
            return folder;
    }
    return {};
}

void LanguageService::setFile(const fs::path& path, std::string_view text, bool onDisk)
{
    const fs::path file = path.lexically_normal();
    auto [it, added] = m_documents.try_emplace(file);
    Document& document = it->second;
    const bool appeared = onDisk && !document.onDisk;
    if (!added && document.text == text && !appeared)
        return;
    std::string before = std::move(document.text);
    document.text = std::string(text);
    document.onDisk = onDisk;
    if (!added)
        ++document.version;
    if (document.open)
    {
        sendChange(file, document, before);
        return;
    }
    if (!onDisk || !m_client || m_client->state() != Client::State::Running)
        return;
    if (appeared && !added)
    {
        // It exists now: the server must look for it again, for imports of it.
        m_client->notify("workspace/didChangeWatchedFiles", {{"changes", {{{"uri", pathToUri(file)}, {"type", 1}}}}});
    }
    else if (appeared)
        m_client->notify("workspace/didChangeWatchedFiles", {{"changes", {{{"uri", pathToUri(file)}, {"type", 1}}}}});
    openDocument(file, document);
}

void LanguageService::setExample(const fs::path& path, std::string_view text)
{
    m_documents.try_emplace(path.lexically_normal()).first->second.isExample = true;
    setFile(path, text, true);
}

void LanguageService::setText(const fs::path& path, std::string_view text)
{
    const auto it = m_documents.find(path.lexically_normal());
    if (it != m_documents.end())
        setFile(path, text, it->second.onDisk);
}

void LanguageService::removeFile(const fs::path& path)
{
    const fs::path file = path.lexically_normal();
    const auto it = m_documents.find(file);
    if (it == m_documents.end())
        return;
    closeDocument(file, it->second);
    // Examples stay on disk.
    if (!it->second.isExample && m_client && m_client->state() == Client::State::Running)
        m_client->notify("workspace/didChangeWatchedFiles", {{"changes", {{{"uri", pathToUri(file)}, {"type", 3}}}}});
    m_documents.erase(it);
    if (m_diagnostics.erase(file) > 0)
    {
        ++m_diagnosticsRevision;
        if (m_needs.onChange)
            m_needs.onChange();
    }
}

void LanguageService::syncFiles(const fs::path& folder, const std::vector<File>& files)
{
    std::set<fs::path> keep;
    for (const File& f : files)
    {
        keep.insert(f.path.lexically_normal());
        setFile(f.path, f.text, f.onDisk);
    }
    std::vector<fs::path> gone;
    for (const auto& [file, document] : m_documents)
    {
        if (inside(file, folder.lexically_normal()) && !keep.contains(file))
            gone.push_back(file);
    }
    for (const fs::path& file : gone)
        removeFile(file);
}

void LanguageService::setRemoteControls(const fs::path& folder, std::string_view base,
                                        const std::vector<RemoteControl>& controls)
{
    const fs::path overlay = m_needs.cache / "remote" / base::sha256Hex(base::pathToUtf8(folder.lexically_normal())).substr(0, 16);
    const fs::path file = overlay / "remote.pyi";
    std::error_code ec;
    if (controls.empty())
    {
        if (fs::remove(file, ec) && m_client && m_client->state() == Client::State::Running)
            m_client->notify("workspace/didChangeWatchedFiles", {{"changes", {{{"uri", pathToUri(file)}, {"type", 3}}}}});
        return;
    }
    const std::string text = remoteStubText(base, controls);
    const base::Result<std::string> old = base::readFile(file);
    if (old && *old == text)
        return;
    if (!base::writeFile(file, text))
        return;
    if (m_client && m_client->state() == Client::State::Running)
        m_client->notify("workspace/didChangeWatchedFiles",
                         {{"changes", {{{"uri", pathToUri(file)}, {"type", old ? 2 : 1}}}}});
}

const std::string* LanguageService::text(const fs::path& file) const
{
    const auto it = m_documents.find(file.lexically_normal());
    return it == m_documents.end() ? nullptr : &it->second.text;
}

int LanguageService::version(const fs::path& file) const
{
    const auto it = m_documents.find(file.lexically_normal());
    return it == m_documents.end() ? 0 : it->second.version;
}

Json LanguageService::configurationFor(const Json& item) const
{
    if (!m_setup || item.value("section", std::string()) != "ty")
        return nullptr;
    fs::path overlay;
    if (const std::optional<fs::path> scope = uriToPath(item.value("scopeUri", std::string())))
    {
        const fs::path folder = folderOf(*scope / "x").empty() ? *scope : folderOf(*scope / "x");
        overlay = m_needs.cache / "remote" / base::sha256Hex(base::pathToUtf8(folder.lexically_normal())).substr(0, 16);
    }
    return {{"configuration", tyConfiguration(m_setup->stubs, overlay)}, {"diagnosticMode", "openFilesOnly"}};
}

Json LanguageService::onRequest(const std::string& method, const Json& params)
{
    if (method == "workspace/configuration")
    {
        Json result = Json::array();
        for (const Json& item : params.value("items", Json::array()))
            result.push_back(configurationFor(item));
        return result;
    }
    if (method == "workspace/workspaceFolders")
        return workspaceFolders();
    if (method == "workspace/diagnostic/refresh")
        schedulePull(std::chrono::milliseconds(0));
    return nullptr; // registerCapability, workDoneProgress/create, refresh requests
}

void LanguageService::onNotification(const std::string& method, const Json& params)
{
    if (method != "textDocument/publishDiagnostics")
        return;
    const std::optional<fs::path> file = uriToPath(params.value("uri", std::string()));
    if (!file)
        return;
    const auto document = m_documents.find(file->lexically_normal());
    if (document == m_documents.end() || document->second.isExample)
        return;
    if (params.contains("version") && params["version"].is_number_integer() &&
        params["version"].get<int>() != document->second.version)
        return; // a newer change is on its way; its diagnostics follow
    storeDiagnostics(document->first,
                     parseDiagnostics(params.value("diagnostics", Json::array()), document->second.text, m_encoding));
}

void LanguageService::storeDiagnostics(const fs::path& file, std::vector<Diagnostic> list)
{
    const auto old = m_diagnostics.find(file);
    if (old == m_diagnostics.end() && list.empty())
        return;
    if (list.empty())
        m_diagnostics.erase(old);
    else
        m_diagnostics[file] = std::move(list);
    ++m_diagnosticsRevision;
    if (m_needs.onChange)
        m_needs.onChange();
}

void LanguageService::schedulePull(std::chrono::milliseconds delay)
{
    if (!m_pull)
        return;
    const Clock::time_point due = Clock::now() + delay;
    // A change keeps putting it off, but never beyond the first due time plus a second.
    if (!m_pullDue || delay.count() == 0)
        m_pullDue = due;
    else
        m_pullDue = std::max(*m_pullDue, due);
}

void LanguageService::tick(Clock::time_point now)
{
    if (m_pullDue && now >= *m_pullDue)
    {
        m_pullDue.reset();
        pullDiagnostics();
    }
}

void LanguageService::pullDiagnostics()
{
    if (!m_client || m_status != Status::Ready)
        return;
    for (auto& [file, document] : m_documents)
    {
        if (!document.open || document.isExample)
            continue;
        if (const auto running = m_pulling.find(file); running != m_pulling.end())
            m_client->cancel(running->second);
        const int version = document.version;
        const fs::path path = file;
        m_pulling[file] = m_client->request(
            "textDocument/diagnostic", {{"textDocument", {{"uri", pathToUri(file)}}}},
            [this, path, version](base::Result<Json> result) {
                m_pulling.erase(path);
                const auto doc = m_documents.find(path);
                if (!result || !result->is_object() || doc == m_documents.end() || doc->second.version != version)
                    return;
                if (result->value("kind", std::string()) != "full")
                    return; // unchanged
                storeDiagnostics(path, parseDiagnostics(result->value("items", Json::array()), doc->second.text, m_encoding));
            });
    }
}

std::vector<std::string> LanguageService::completionTriggers() const
{
    if (!m_client)
        return {};
    return strings(m_client->capabilities().value("completionProvider", Json::object()).value("triggerCharacters", Json()));
}

std::vector<std::string> LanguageService::signatureTriggers() const
{
    if (!m_client)
        return {};
    const Json provider = m_client->capabilities().value("signatureHelpProvider", Json::object());
    std::vector<std::string> all = strings(provider.value("triggerCharacters", Json()));
    for (std::string& s : strings(provider.value("retriggerCharacters", Json())))
        all.push_back(std::move(s));
    return all;
}

bool LanguageService::supports(std::string_view capability) const
{
    if (!m_client || m_status != Status::Ready)
        return false;
    const Json& caps = m_client->capabilities();
    const auto it = caps.find(std::string(capability));
    return it != caps.end() && !it->is_null() && *it != false;
}

template <class T, class F>
int LanguageService::ask(const fs::path& path, const std::string& method, Json params, Reply<T> reply, F parse)
{
    const fs::path file = path.lexically_normal();
    const auto it = m_documents.find(file);
    if (!m_client || m_status != Status::Ready || it == m_documents.end() || !it->second.open)
        return 0;
    params["textDocument"] = {{"uri", pathToUri(file)}};
    const int version = it->second.version;
    return m_client->request(method, std::move(params),
                             [this, file, version, reply = std::move(reply), parse = std::move(parse)](base::Result<Json> result) {
                                 const auto doc = m_documents.find(file);
                                 if (doc == m_documents.end() || doc->second.version != version)
                                     return; // the text changed meanwhile
                                 reply(parse(result, doc->second.text));
                             });
}

int LanguageService::complete(const fs::path& file, Position at, Reply<CompletionList> reply, std::string trigger)
{
    const std::string* source = text(file);
    if (!source)
        return 0;
    Json params = {{"position", positionToJson(at, *source, m_encoding)}};
    params["context"] = trigger.empty() ? Json{{"triggerKind", 1}} : Json{{"triggerKind", 2}, {"triggerCharacter", trigger}};
    return ask<CompletionList>(file, "textDocument/completion", std::move(params), std::move(reply),
                               [this](const base::Result<Json>& r, const std::string& t) {
                                   return r ? parseCompletion(*r, t, m_encoding) : CompletionList{};
                               });
}

int LanguageService::resolve(const fs::path& file, const CompletionItem& item, Reply<CompletionItem> reply)
{
    if (!supports("completionProvider") ||
        !m_client->capabilities()["completionProvider"].value("resolveProvider", false))
        return 0;
    const fs::path normal = file.lexically_normal();
    const auto it = m_documents.find(normal);
    if (it == m_documents.end())
        return 0;
    const int version = it->second.version;
    return m_client->request("completionItem/resolve", item.raw,
                             [this, normal, version, item, reply = std::move(reply)](base::Result<Json> r) {
                                 const auto doc = m_documents.find(normal);
                                 if (doc == m_documents.end() || doc->second.version != version)
                                     return;
                                 reply(r && r->is_object() ? parseCompletionItem(*r, doc->second.text, m_encoding) : item);
                             });
}

int LanguageService::hover(const fs::path& file, Position at, Reply<std::optional<Hover>> reply)
{
    const std::string* source = text(file);
    if (!source || !supports("hoverProvider"))
        return 0;
    return ask<std::optional<Hover>>(file, "textDocument/hover", {{"position", positionToJson(at, *source, m_encoding)}},
                                     std::move(reply), [this](const base::Result<Json>& r, const std::string& t) {
                                         return r ? parseHover(*r, t, m_encoding) : std::nullopt;
                                     });
}

int LanguageService::signatureHelp(const fs::path& file, Position at, Reply<std::optional<SignatureHelp>> reply)
{
    const std::string* source = text(file);
    if (!source || !supports("signatureHelpProvider"))
        return 0;
    return ask<std::optional<SignatureHelp>>(file, "textDocument/signatureHelp",
                                             {{"position", positionToJson(at, *source, m_encoding)}}, std::move(reply),
                                             [](const base::Result<Json>& r, const std::string&) {
                                                 return r ? parseSignatureHelp(*r) : std::nullopt;
                                             });
}

namespace
{
/// Text of files for positions in answers: our documents, else the file on disk.
TextOf textSource(const LanguageService& service)
{
    auto cache = std::make_shared<std::map<fs::path, std::string>>();
    return [&service, cache](const fs::path& file) -> const std::string* {
        if (const std::string* t = service.text(file))
            return t;
        const auto it = cache->find(file);
        if (it != cache->end())
            return &it->second;
        base::Result<std::string> content = base::readFile(file);
        return &cache->emplace(file, content ? std::move(*content) : std::string()).first->second;
    };
}
} // namespace

int LanguageService::definition(const fs::path& file, Position at, Reply<std::vector<Location>> reply)
{
    const std::string* source = text(file);
    if (!source || !supports("definitionProvider"))
        return 0;
    return ask<std::vector<Location>>(file, "textDocument/definition", {{"position", positionToJson(at, *source, m_encoding)}},
                                      std::move(reply), [this](const base::Result<Json>& r, const std::string&) {
                                          return r ? parseLocations(*r, textSource(*this), m_encoding) : std::vector<Location>{};
                                      });
}

int LanguageService::references(const fs::path& file, Position at, Reply<std::vector<Location>> reply)
{
    const std::string* source = text(file);
    if (!source || !supports("referencesProvider"))
        return 0;
    return ask<std::vector<Location>>(file, "textDocument/references",
                                      {{"position", positionToJson(at, *source, m_encoding)},
                                       {"context", {{"includeDeclaration", true}}}},
                                      std::move(reply), [this](const base::Result<Json>& r, const std::string&) {
                                          return r ? parseLocations(*r, textSource(*this), m_encoding) : std::vector<Location>{};
                                      });
}

int LanguageService::rename(const fs::path& file, Position at, std::string newName, Reply<base::Result<WorkspaceEdit>> reply)
{
    const std::string* source = text(file);
    if (!source || !supports("renameProvider"))
        return 0;
    return ask<base::Result<WorkspaceEdit>>(
        file, "textDocument/rename", {{"position", positionToJson(at, *source, m_encoding)}, {"newName", std::move(newName)}},
        std::move(reply), [this](const base::Result<Json>& r, const std::string&) -> base::Result<WorkspaceEdit> {
            if (!r)
                return base::fail(r.error());
            return parseWorkspaceEdit(*r, textSource(*this), m_encoding);
        });
}

int LanguageService::symbols(const fs::path& file, Reply<std::vector<Symbol>> reply)
{
    if (!supports("documentSymbolProvider"))
        return 0;
    return ask<std::vector<Symbol>>(file, "textDocument/documentSymbol", Json::object(), std::move(reply),
                                    [this](const base::Result<Json>& r, const std::string& t) {
                                        return r ? parseSymbols(*r, t, m_encoding) : std::vector<Symbol>{};
                                    });
}

int LanguageService::semanticTokens(const fs::path& file, Reply<std::vector<SemanticToken>> reply)
{
    if (!supports("semanticTokensProvider") || m_legend.types.empty())
        return 0;
    return ask<std::vector<SemanticToken>>(file, "textDocument/semanticTokens/full", Json::object(), std::move(reply),
                                           [this](const base::Result<Json>& r, const std::string& t) {
                                               return r ? parseSemanticTokens(*r, t, m_encoding)
                                                        : std::vector<SemanticToken>{};
                                           });
}

void LanguageService::cancel(int id)
{
    if (m_client && id != 0)
        m_client->cancel(id);
}

} // namespace b2op::lsp
