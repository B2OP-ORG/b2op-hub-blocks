#include "DevicePanels.h"

#include "base/Files.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "settings/Schema.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <fmt/format.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <atomic>
#include <utility>

namespace b2op::ui
{

using base::Result;
using device::Bytes;
using device::DirEntry;
using device::HubClient;
using device::Part;
using device::Session;
using i18n::tr;

namespace
{

constexpr std::size_t kMaxShown = 512 * 1024;

std::string join(const std::string& folder, const std::string& name)
{
    return folder.ends_with('/') ? folder + name : folder + "/" + name;
}

std::string parentOf(const std::string& path)
{
    const std::size_t slash = path.rfind('/');
    return slash == 0 || slash == std::string::npos ? "/" : path.substr(0, slash);
}

std::string baseName(const std::string& path)
{
    return path.substr(path.rfind('/') + 1);
}

/// Valid UTF-8 without control characters, i.e. something that can be shown.
bool isText(std::string_view content)
{
    for (std::size_t i = 0; i < content.size();)
    {
        const auto c = static_cast<unsigned char>(content[i]);
        if (c < 0x80)
        {
            if (c < 0x20 && c != '\n' && c != '\r' && c != '\t' && c != '\f')
                return false;
            ++i;
            continue;
        }
        const std::size_t more = c >= 0xF0 && c < 0xF5 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 ? 1 : 0;
        if (more == 0 || c >= 0xF5 || i + more >= content.size())
            return false;
        for (std::size_t k = 1; k <= more; ++k)
        {
            if ((static_cast<unsigned char>(content[i + k]) & 0xC0) != 0x80)
                return false;
        }
        i += more + 1;
    }
    return true;
}

std::string formatSize(std::size_t bytes)
{
    if (bytes < 1000)
        return fmt::format("{} B", bytes);
    if (bytes < 1'000'000)
        return fmt::format("{:.1f} kB", static_cast<double>(bytes) / 1e3);
    return fmt::format("{:.1f} MB", static_cast<double>(bytes) / 1e6);
}

const char* iconFor(const std::string& name)
{
    const auto endsWith = [&](std::initializer_list<std::string_view> endings) {
        return std::ranges::any_of(endings, [&](std::string_view ending) { return name.ends_with(ending); });
    };
    if (endsWith({".py", ".mpy", ".blk", ".json"}))
        return icons::kFileCode;
    if (endsWith({".png", ".jpg", ".jpeg", ".bmp", ".gif"}))
        return icons::kFileImage;
    return endsWith({".txt", ".md", ".csv", ".log"}) ? icons::kFileText : icons::kFile;
}

/// A file with everything in it. Reports each name before it goes.
Result<> removeTree(HubClient& client, const std::string& path, bool isFolder, const std::stop_token& stop,
                    const std::function<void(const std::string&)>& report)
{
    if (stop.stop_requested())
        return base::fail(device::errors::kCancelled, "Cancelled");
    if (isFolder)
    {
        const Result<std::vector<DirEntry>> entries = client.listFolder(path);
        if (!entries)
            return base::fail(entries.error());
        for (const DirEntry& entry : *entries)
        {
            if (Result<> removed = removeTree(client, join(path, entry.name), entry.isFolder, stop, report); !removed)
                return removed;
        }
    }
    report(path);
    return client.remove(path);
}

/// A text file on a hub, to look at.
class DeviceTextDocument final : public Document
{
  public:
    DeviceTextDocument(std::string key, std::string device, std::string path, std::string text)
        : m_key(std::move(key)), m_device(std::move(device)), m_path(std::move(path)), m_text(std::move(text))
    {
    }
    std::string id() const override { return "device:" + m_key + ":" + m_path; }
    std::string title() const override { return baseName(m_path); }
    const char* icon() const override { return icons::kLock; }
    bool isModified() const override { return false; }
    void draw() override
    {
        ImGui::SetCursorPos({px(8), ImGui::GetCursorPosY() + px(3)});
        helpText(tr("desktop.files.readOnly", {{"path", m_path}, {"device", m_device}}));
        ImGui::PushFont(fonts().code, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
        ImGui::InputTextMultiline("##text", &m_text, ImGui::GetContentRegionAvail(), ImGuiInputTextFlags_ReadOnly);
        ImGui::PopStyleVar();
        ImGui::PopFont();
    }

  private:
    std::string m_key;
    std::string m_device;
    std::string m_path;
    std::string m_text;
};

} // namespace

std::string DeviceFilesPanel::title() const
{
    return tr("desktop.panels.files");
}

const char* DeviceFilesPanel::icon() const
{
    return icons::kHardDrive;
}

// ── Folder ───────────────────────────────────────────────────────────────────────────────

bool DeviceFilesPanel::mayChange() const
{
    const Session* device = session();
    return device && !device->isRunning() && !device->isClosing();
}

void DeviceFilesPanel::show(Session& session)
{
    // Boards without a card have their files in the chip itself.
    const bool card = session.profile().has("sd");
    const std::string top = card && !m_ui.settings.get(settings::kAllowRoot) ? "/sd" : "/";
    const bool sameDevice = session.key() == m_key;
    if (sameDevice && top == m_top)
        return;
    m_top = top;
    m_key = session.key();
    if (!sameDevice || !m_folder.starts_with(m_top))
        openFolder(card ? "/sd" : "/");
}

void DeviceFilesPanel::openFolder(std::string folder)
{
    m_folder = std::move(folder);
    m_entries.clear();
    m_error.reset();
    m_tree.select({});
    refresh();
}

void DeviceFilesPanel::refresh()
{
    Session* device = session();
    if (!device)
        return;
    m_loading = true;
    const int request = ++m_request;
    device->run<std::vector<DirEntry>>(
        [folder = m_folder](HubClient& client, const std::stop_token&) { return client.listFolder(folder); },
        [this, request](Result<std::vector<DirEntry>> entries) {
            if (request != m_request)
                return;
            m_loading = false;
            if (!entries)
            {
                m_entries.clear();
                m_error = entries.error();
                return;
            }
            m_error.reset();
            m_entries = std::move(*entries);
            // Folders first, names without regard to capitals.
            std::ranges::sort(m_entries, [](const DirEntry& a, const DirEntry& b) {
                if (a.isFolder != b.isFolder)
                    return a.isFolder;
                const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : static_cast<int>(c); };
                return std::ranges::lexicographical_compare(a.name, b.name, {}, lower, lower);
            });
        });
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────

void DeviceFilesPanel::draw()
{
    Session* device = m_ui.inspected();
    if (!device)
    {
        m_key.clear();
        emptyNote(tr("deviceFiles.connectHub"), icons::kHardDrive);
        return;
    }
    if (!device->has(Part::Files))
    {
        emptyNote(tr("deviceFiles.noStorage"), icons::kHardDrive);
        return;
    }
    show(*device);
    drawToolbar(*device);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, px(3)});
    ImGui::BeginChild("entries", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    drawEntries();
    drawMenus();
    ImGui::EndChild();
}

void DeviceFilesPanel::drawToolbar(const Session& session)
{
    const bool change = mayChange();
    const std::string why = session.isRunning() ? tr("desktop.files.running") : "";
    const auto explained = [&](const std::string& text) { return why.empty() ? text : text + "\n" + why; };
    beginToolbar("toolbar");
    if (iconButton("up", icons::kArrowUp, tr("deviceFiles.up"), {.enabled = m_folder != m_top && m_folder != "/"}))
        openFolder(parentOf(m_folder));

    // The folder as links. If it is too long, its beginning is left out.
    const float buttons = 3 * (iconButtonWidth() + px(4));
    const float space = ImGui::GetContentRegionAvail().x - buttons;
    std::vector<std::pair<std::string, std::string>> parts{
        {m_top, tr(m_top == "/sd" ? "desktop.files.home" : "desktop.files.root")}};
    for (std::size_t at = m_top == "/" ? 0 : m_top.size(); at < m_folder.size() && m_folder != "/";)
    {
        const std::size_t end = std::min(m_folder.find('/', at + 1), m_folder.size());
        parts.emplace_back(m_folder.substr(0, end), m_folder.substr(at + 1, end - at - 1));
        at = end;
    }
    const std::string separator = " / ";
    const auto widthOf = [&](std::size_t first) {
        float width = 0;
        for (std::size_t i = first; i < parts.size(); ++i)
            width += ImGui::CalcTextSize((parts[i].second + (i + 1 < parts.size() ? separator : "")).c_str()).x;
        return width;
    };
    std::size_t first = 0;
    while (first + 1 < parts.size() && widthOf(first) > space)
        ++first;
    std::string target;
    for (std::size_t i = first; i < parts.size(); ++i)
    {
        const bool last = i + 1 == parts.size();
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        const std::string name = last ? fitText(parts[i].second, std::max(space, px(20))) : parts[i].second;
        if (last)
            ImGui::TextUnformatted(name.c_str());
        else
            ImGui::TextDisabled("%s", name.c_str());
        if (!last && ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (!last && ImGui::IsItemClicked())
            target = parts[i].first;
        if (!last)
        {
            ImGui::SameLine(0, 0);
            ImGui::TextDisabled("%s", separator.c_str());
            ImGui::SameLine(0, 0);
        }
        ImGui::PopID();
    }

    toolbarRight(buttons - px(4));
    if (iconButton("upload", icons::kUpload, explained(tr("deviceFiles.uploadFromComputer")), {.enabled = change}))
        upload();
    if (iconButton("folder", icons::kFolderPlus, explained(tr("deviceFiles.newFolder")), {.enabled = change}))
        createFolder();
    if (iconButton("refresh", icons::kRefreshCw, tr("common.refresh"), {.enabled = !m_loading}))
        refresh();
    endToolbar();
    if (!target.empty())
        openFolder(target);
}

void DeviceFilesPanel::drawEntries()
{
    if (m_error)
    {
        ImGui::Indent(px(8));
        warningBox(tr(*m_error));
        ImGui::Unindent(px(8));
        return;
    }
    if (m_entries.empty())
    {
        if (m_loading)
            emptyNote(tr("common.loading"));
        else
            emptyNote(tr("deviceFiles.empty"), icons::kFolderOpen);
        return;
    }
    std::vector<TreeView::Row> rows;
    for (const DirEntry& entry : m_entries)
        rows.push_back({.id = entry.name,
                        .label = entry.name,
                        .icon = entry.isFolder ? icons::kFolder : iconFor(entry.name),
                        .folder = entry.isFolder,
                        .draggable = mayChange()});
    const TreeView::Events events = m_tree.draw("b2op-device-file", rows);
    const auto find = [&](const std::string& name) { return std::ranges::find(m_entries, name, &DirEntry::name); };
    if (!events.menu.empty())
    {
        m_menuEntry = events.menu;
        m_openEntryMenu = true;
    }
    if (!events.renamed.empty() && mayChange())
        renameTo(events.renamed, std::string(base::trim(events.newName)));
    if (!events.dropped.empty() && events.dropped != events.dropTarget && mayChange())
        moveInto(events.dropped, events.dropTarget);
    const std::string& opened = events.toggled.empty() ? events.activated : events.toggled;
    if (const auto entry = find(opened); !opened.empty() && entry != m_entries.end())
        openEntry(DirEntry(*entry));
}

void DeviceFilesPanel::drawMenus()
{
    if (std::exchange(m_openEntryMenu, false))
        ImGui::OpenPopup("entry");
    else if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
        ImGui::OpenPopup("folder");

    const bool change = mayChange();
    const auto item = [](const char* icon, const std::string& label, bool enabled = true) {
        return ImGui::MenuItem((std::string(icon) + "  " + label).c_str(), nullptr, false, enabled);
    };
    const auto why = [&] {
        if (session() && session()->isRunning())
        {
            ImGui::Separator();
            helpText(tr("desktop.files.running"));
        }
    };
    if (ImGui::BeginPopup("entry"))
    {
        const auto found = std::ranges::find(m_entries, m_menuEntry, &DirEntry::name);
        if (found == m_entries.end())
        {
            ImGui::CloseCurrentPopup();
        }
        else
        {
            const DirEntry entry = *found;
            if (entry.isFolder)
            {
                if (item(icons::kFolderOpen, tr("common.open")))
                    openEntry(entry);
            }
            else
            {
                if (item(icons::kEye, tr("desktop.files.view")))
                    view(entry.name);
                if (item(icons::kDownload, tr("deviceFiles.download")))
                    download(entry.name);
            }
            ImGui::Separator();
            if (item(icons::kPencil, tr("common.rename"), change))
                m_tree.startRename(entry.name, entry.name);
            if (!entry.isFolder && item(icons::kCopy, tr("deviceFiles.copyToMenu"), change))
                copyOrMove(entry.name, true);
            if (item(icons::kMove, tr("deviceFiles.moveToMenu"), change))
                copyOrMove(entry.name, false);
            ImGui::Separator();
            if (item(icons::kTrash2, tr("common.deleteEllipsis"), change))
                remove(entry);
            why();
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("folder"))
    {
        if (item(icons::kUpload, tr("deviceFiles.uploadFromComputer"), change))
            upload();
        if (item(icons::kFolderPlus, tr("deviceFiles.newFolder"), change))
            createFolder();
        ImGui::Separator();
        if (item(icons::kRefreshCw, tr("common.refresh")))
            refresh();
        why();
        ImGui::EndPopup();
    }
}

void DeviceFilesPanel::openEntry(const DirEntry& entry)
{
    if (entry.isFolder)
        openFolder(join(m_folder, entry.name));
    else
        view(entry.name);
}

// ── Transfers ────────────────────────────────────────────────────────────────────────────

void DeviceFilesPanel::report(Operation operation, const base::Error& error, const std::string& key)
{
    constexpr const char* names[] = {"rename", "copy", "move", "delete", "download", "upload", "createFolder"};
    const std::string name = names[static_cast<int>(operation)];
    device::ConsoleLog& console = m_ui.manager.console();
    if (device::errors::isCancelled(error))
    {
        console.note(tr("deviceFiles.log.cancelled", {{"op", tr("deviceFiles.ops." + name)}}), key);
        return;
    }
    const std::string text = tr(error);
    console.note(tr("deviceFiles.log.failed", {{"op", tr("deviceFiles.ops." + name)}, {"error", text}}), key, true);
    m_ui.dialogs.message(tr("deviceFiles.failed." + name), text);
}

HubClient::Progress DeviceFilesPanel::reporter(const std::shared_ptr<Progress>& progress) const
{
    // Only the newest state is of interest, so at most one report waits for the main thread.
    struct State
    {
        std::atomic<std::size_t> done = 0;
        std::atomic<std::size_t> total = 0;
        std::atomic<bool> posted = false;
    };
    return [state = std::make_shared<State>(), weak = std::weak_ptr(progress), &queue = m_ui.queue](std::size_t done,
                                                                                                    std::size_t total) {
        state->done = done;
        state->total = total;
        if (state->posted.exchange(true))
            return;
        queue.post([state, weak] {
            state->posted = false;
            const std::shared_ptr<Progress> alive = weak.lock();
            const std::size_t whole = state->total;
            if (!alive || whole == 0)
                return;
            alive->setFraction(static_cast<float>(state->done) / static_cast<float>(whole));
            alive->setDetail(
                tr("desktop.files.amount", {{"done", formatSize(state->done)}, {"total", formatSize(whole)}}));
        });
    };
}

void DeviceFilesPanel::read(const std::string& name, std::function<void(std::string)> done)
{
    Session* device = session();
    if (!device)
        return;
    const std::shared_ptr<Progress> progress =
        m_ui.notices.startProgress(tr("desktop.files.downloading", {{"name", name}}));
    std::stop_source task = device->run<Bytes>(
        [path = join(m_folder, name), report = reporter(progress)](HubClient& client, const std::stop_token& stop) {
            return client.readFile(path, stop, report);
        },
        [this, key = m_key, done = std::move(done), progress](const Result<Bytes>& content) {
            if (content)
                done(std::string(device::asText(*content)));
            else
                report(Operation::Download, content.error(), key);
        },
        {Session::Lane::Commands, Session::Activity::Transfer});
    progress->setCancel([task]() mutable { task.request_stop(); });
}

void DeviceFilesPanel::view(const std::string& name)
{
    read(name, [this, key = m_key, path = join(m_folder, name), name](std::string content) {
        if (content.size() > kMaxShown)
            m_ui.dialogs.message(name, tr("desktop.files.tooBig", {{"name", name}}));
        else if (!isText(content))
            m_ui.dialogs.message(name, tr("desktop.files.notText", {{"name", name}}));
        else
            m_ui.editors.open(
                std::make_unique<DeviceTextDocument>(key, m_ui.manager.label(key), path, std::move(content)));
    });
}

void DeviceFilesPanel::download(const std::string& name)
{
    m_ui.picker.pick(
        {.mode = PickRequest::Mode::SaveFile, .title = tr("desktop.files.downloadTitle"), .fileName = name},
        [this, name, key = m_key, folder = m_folder](const std::optional<std::filesystem::path>& target) {
            if (!target || key != m_key || folder != m_folder)
                return;
            read(name, [this, target = *target](const std::string& content) {
                const std::string file = base::pathToUtf8(target.filename());
                if (const Result<> written = base::writeFile(target, content))
                    m_ui.notices.show(NoticeKind::Success, tr("desktop.files.downloaded", {{"file", file}}));
                else
                    m_ui.dialogs.message(tr("deviceFiles.failed.download"), tr(written.error()));
            });
        });
}

void DeviceFilesPanel::change(Operation operation, std::function<Result<>(HubClient&, const std::stop_token&)> work,
                              std::shared_ptr<Progress> progress, std::function<void()> done)
{
    Session* device = session();
    if (!device)
        return;
    std::stop_source task =
        device->run<void>(std::move(work),
                          [this, operation, key = m_key, progress, done = std::move(done)](const Result<>& result) {
                              if (!result)
                                  report(operation, result.error(), key);
                              else if (done)
                                  done();
                              if (key == m_key)
                                  refresh();
                          },
                          {Session::Lane::Commands, progress ? Session::Activity::Transfer : Session::Activity::Busy});
    if (progress)
        progress->setCancel([task]() mutable { task.request_stop(); });
}

void DeviceFilesPanel::upload()
{
    const auto start = [this](const std::filesystem::path& file) {
        const std::string name = base::pathToUtf8(file.filename());
        const std::shared_ptr<Progress> progress =
            m_ui.notices.startProgress(tr("deviceFiles.uploading", {{"name", name}}));
        change(
            Operation::Upload,
            [file, path = join(m_folder, name), report = reporter(progress)](HubClient& client,
                                                                             const std::stop_token& stop) -> Result<> {
                const Result<std::string> content = base::readFile(file);
                if (!content)
                    return base::fail(content.error());
                return client.writeFile(path, device::asBytes(*content), stop, report);
            },
            progress,
            [this, name] { m_ui.notices.show(NoticeKind::Success, tr("desktop.files.uploaded", {{"name", name}})); });
    };
    m_ui.picker.pick({.mode = PickRequest::Mode::OpenFile, .title = tr("desktop.files.uploadTitle")},
                     [this, start, key = m_key, folder = m_folder](const std::optional<std::filesystem::path>& file) {
                         // Meanwhile the hub may have gone, or the user may look at another folder.
                         if (!file || key != m_key || folder != m_folder || !mayChange())
                             return;
                         const std::string name = base::pathToUtf8(file->filename());
                         const auto same = std::ranges::find(m_entries, name, &DirEntry::name);
                         if (same == m_entries.end())
                         {
                             start(*file);
                             return;
                         }
                         m_ui.dialogs.confirm({.title = tr("desktop.files.replaceTitle", {{"name", name}}),
                                               .body = tr("desktop.files.replaceBody"),
                                               .confirm = tr("desktop.picker.replace")},
                                              [start, file = *file](bool confirmed) {
                                                  if (confirmed)
                                                      start(file);
                                              });
                     });
}

// ── Other changes ────────────────────────────────────────────────────────────────────────

void DeviceFilesPanel::renameTo(const std::string& name, const std::string& newName)
{
    if (newName.empty() || newName == name || newName.contains('/'))
        return;
    change(Operation::Rename, [from = join(m_folder, name), to = join(m_folder, newName)](
                                  HubClient& client, const std::stop_token&) { return client.move(from, to); });
}

void DeviceFilesPanel::moveInto(const std::string& name, const std::string& folder)
{
    change(Operation::Move, [from = join(m_folder, name), to = join(join(m_folder, folder), name)](
                                HubClient& client, const std::stop_token&) { return client.move(from, to); });
}

void DeviceFilesPanel::copyOrMove(const std::string& name, bool copy)
{
    const std::string from = join(m_folder, name);
    m_ui.dialogs.prompt({.title = tr(copy ? "deviceFiles.copyTo" : "deviceFiles.moveTo", {{"name", name}}),
                         .text = from,
                         .confirm = tr(copy ? "deviceFiles.copy" : "deviceFiles.move"),
                         .validate =
                             [top = m_top](const std::string& path) {
                                 const std::string_view trimmed = base::trim(path);
                                 if (!trimmed.starts_with('/') || trimmed.ends_with('/'))
                                     return tr("deviceFiles.absolutePath");
                                 if (top != "/" && !trimmed.starts_with(top + "/"))
                                     return tr(device::errors::kOutsideCard);
                                 return std::string();
                             }},
                        [this, from, copy, name](const std::optional<std::string>& to) {
                            if (!to || *to == from || !mayChange())
                                return;
                            if (!copy)
                            {
                                change(Operation::Move, [from, to = *to](HubClient& client, const std::stop_token&) {
                                    return client.move(from, to);
                                });
                                return;
                            }
                            change(
                                Operation::Copy,
                                [from, to = *to](HubClient& client, const std::stop_token& stop) {
                                    return client.copy(from, to, stop);
                                },
                                m_ui.notices.startProgress(tr("desktop.files.copying", {{"name", name}})));
                        });
}

void DeviceFilesPanel::remove(const DirEntry& entry)
{
    const std::string path = join(m_folder, entry.name);
    m_ui.dialogs.confirm(
        {.title = tr("deviceFiles.deleteTitle", {{"path", path}}),
         .body = tr(entry.isFolder ? "desktop.files.deleteFolderBody" : "deviceFiles.deleteFileBody"),
         .confirm = tr("common.delete"),
         .danger = true},
        [this, path, entry](bool confirmed) {
            if (!confirmed || !mayChange())
                return;
            const std::shared_ptr<Progress> progress =
                m_ui.notices.startProgress(tr("desktop.files.deleting", {{"name", entry.name}}));
            const auto tell = [weak = std::weak_ptr(progress), &queue = m_ui.queue](const std::string& name) {
                queue.post([weak, name] {
                    if (const std::shared_ptr<Progress> alive = weak.lock())
                        alive->setDetail(name);
                });
            };
            change(
                Operation::Delete,
                [path, isFolder = entry.isFolder, tell](HubClient& client, const std::stop_token& stop) {
                    return removeTree(client, path, isFolder, stop, tell);
                },
                progress);
        });
}

void DeviceFilesPanel::createFolder()
{
    m_ui.dialogs.prompt({.title = tr("deviceFiles.newFolderTitle"),
                         .text = tr("deviceFiles.newFolderDefault"),
                         .validate =
                             [](const std::string& name) {
                                 const std::string_view trimmed = base::trim(name);
                                 return trimmed.empty() || trimmed.contains('/') ? tr("deviceFiles.folderNameNoSlash")
                                                                                 : std::string();
                             }},
                        [this](const std::optional<std::string>& name) {
                            if (name && mayChange())
                                change(Operation::CreateFolder,
                                       [path = join(m_folder, *name)](HubClient& client, const std::stop_token&) {
                                           return client.makeFolder(path);
                                       });
                        });
}

} // namespace b2op::ui
