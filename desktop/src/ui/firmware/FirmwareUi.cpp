#include "FirmwareUi.h"

#include "base/Http.h"
#include "base/Json.h"
#include "base/Strings.h"
#include "device/DeviceManager.h"
#include "firmware/Esptool.h"
#include "i18n/Translations.h"
#include "settings/Schema.h"
#include "ui/Dialogs.h"
#include "ui/FilePicker.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui.h>

#include <algorithm>
#include <cstdlib>

namespace b2op::ui
{

using base::Json;
using firmware::Updater;
using i18n::tr;
namespace fs = std::filesystem;

namespace
{

constexpr std::string_view kReleasesUrl = "https://api.github.com/repos/B2OP-ORG/b2op-hub-blocks/releases/latest";
constexpr long long kDay = 24 * 60 * 60;

long long nowSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string boardKey(const firmware::Entry& e)
{
    return e.board + "|" + e.revision;
}

/// HELLO says "1.0.0" for some boards, the catalog "v1.0.0".
const firmware::Entry* entryFor(const firmware::Catalog& catalog, const std::string& board, const std::string& revision)
{
    if (const firmware::Entry* e = catalog.find(board, revision))
        return e;
    if (!revision.empty() && revision[0] != 'v')
        return catalog.find(board, "v" + revision);
    return nullptr;
}

} // namespace

FirmwareUi::FirmwareUi(Needs needs) : m_needs(std::move(needs)), m_store(m_needs.paths.cache)
{
    m_updater = makeUpdater();
    if (const base::Result<Json> saved = base::readJsonFile(m_needs.paths.state / "updates.json"); saved && saved->is_object())
    {
        const Json& s = *saved;
        if (s.contains("skippedFirmware") && s["skippedFirmware"].is_object())
            for (const auto& [k, v] : s["skippedFirmware"].items())
                if (v.is_string())
                    m_saved.skippedFirmware[k] = v.get<std::string>();
        if (s.contains("laterFirmware") && s["laterFirmware"].is_object())
            for (const auto& [k, v] : s["laterFirmware"].items())
                if (v.is_number_integer())
                    m_saved.laterFirmware[k] = v.get<long long>();
        m_saved.skippedApp = s.value("skippedApp", "");
        m_saved.laterApp = s.value("laterApp", 0LL);
        m_saved.appCheckedAt = s.value("appCheckedAt", 0LL);
    }
}

std::unique_ptr<Updater> FirmwareUi::makeUpdater()
{
    return std::make_unique<Updater>(Updater::Needs{
        .devices = m_needs.devices,
        .queue = m_needs.queue,
        .store = m_store,
        .findEsptool =
            [this] {
                firmware::EsptoolSources sources;
                const auto tools = m_needs.settings.tools();
                if (const auto it = tools.find(base::Tool::Esptool); it != tools.end() && !it->second.empty())
                    sources.configured = it->second;
                if (m_needs.paths.tools)
                    sources.wheels = *m_needs.paths.tools / "esptool-wheels";
                sources.unpackTarget = m_needs.paths.data / "esptool";
                sources.python = m_needs.findPython ? m_needs.findPython() : nullptr;
                sources.locator.settings = tools;
                sources.locator.bundledTools = m_needs.paths.tools;
                return [sources](std::stop_token stop) { return firmware::findEsptool(sources, std::move(stop)); };
            }});
}

FirmwareUi::~FirmwareUi()
{
    *m_self = nullptr;
    for (std::jthread& t : m_threads)
        t.request_stop();
}

void FirmwareUi::saveState() const
{
    Json j = {{"skippedFirmware", Json::object()}, {"laterFirmware", Json::object()}, {"skippedApp", m_saved.skippedApp},
              {"laterApp", m_saved.laterApp}, {"appCheckedAt", m_saved.appCheckedAt}};
    for (const auto& [k, v] : m_saved.skippedFirmware)
        j["skippedFirmware"][k] = v;
    for (const auto& [k, v] : m_saved.laterFirmware)
        j["laterFirmware"][k] = v;
    (void)base::writeJsonFile(m_needs.paths.state / "updates.json", j);
}

std::string FirmwareUi::catalogUrl() const
{
    if (std::string set = m_needs.settings.get(settings::kFirmwareCatalogUrl); !set.empty())
        return set;
    if (const char* variable = std::getenv(std::string(firmware::kCatalogUrlVariable).c_str()); variable && *variable)
        return variable;
    return std::string(firmware::kCatalogUrl);
}

void FirmwareUi::loadCatalog(bool quiet)
{
    if (m_load == Load::Loading)
        return;
    m_load = Load::Loading;
    const std::string url = catalogUrl();
    const firmware::Store* store = &m_store;
    m_threads.emplace_back([url, store, self = m_self, q = &m_needs.queue, quiet](std::stop_token stop) {
        bool offline = false;
        base::Result<firmware::Catalog> got = store->catalog(url, stop, &offline);
        if (stop.stop_requested())
            return;
        q->post([self, got = std::move(got), offline, quiet] {
            FirmwareUi* me = *self;
            if (!me)
                return;
            me->m_loadedAt = Clock::now();
            if (!got)
            {
                me->m_load = Load::Failed;
                me->m_loadError = tr(got.error());
                return;
            }
            me->m_catalog = *got;
            me->m_catalogOffline = offline;
            me->m_load = Load::Ready;
            (void)quiet;
        });
    });
}

// ── The window ───────────────────────────────────────────────────────────────────────────────

void FirmwareUi::open(const std::string& hubKey)
{
    if (m_open)
        return;
    m_open = true;
    m_hubKey = hubKey;
    m_board.clear();
    m_revision.clear();
    m_version.clear();
    m_search.clear();
    m_eraseAll = false;
    m_folder.reset();
    m_locked = false;
    m_portChosen = false;
    m_port.clear();
    m_newPorts.clear();
    m_portsBefore.clear();
    if (const device::Session* s = m_needs.devices.find(hubKey))
    {
        m_board = s->hello().boardName;
        m_revision = s->hello().boardVersion;
        if (s->link() == device::LinkKind::Serial)
        {
            m_port = s->linkName();
            m_portChosen = true;
        }
        m_locked = true;
    }
    refreshPorts();
    for (const auto& [path, label] : m_ports)
        m_portsBefore.insert(path);
    if (m_load != Load::Ready || !m_loadedAt || Clock::now() - *m_loadedAt > std::chrono::hours(1))
        loadCatalog(false);
    m_needs.dialogs.custom(tr("firmware.title"), 560, [this, self = m_self] { return *self && draw(); }, [this, self = m_self] {
        if (*self)
            m_open = false;
    });
}

const firmware::Entry* FirmwareUi::selected() const
{
    if (const firmware::Entry* e = entryFor(m_catalog, m_board, m_revision))
        return e;
    const auto revisions = m_catalog.revisions(m_board);
    return revisions.empty() ? nullptr : revisions.front();
}

void FirmwareUi::refreshPorts()
{
    m_ports.clear();
    for (const device::DeviceManager::Found& f : m_needs.devices.found())
    {
        if (f.link != device::LinkKind::Serial)
            continue;
        m_ports.emplace_back(f.address, f.name.empty() ? f.address : f.address + " — " + f.name);
    }
    // Boards in their bootloader often come as a new port: suggested.
    for (const auto& [path, label] : m_ports)
        if (!m_portsBefore.empty() && !m_portsBefore.contains(path) && m_newPorts.insert(path).second && !m_portChosen)
            m_port = path;
    if (m_port.empty() && !m_ports.empty())
        m_port = m_ports.front().first;
}

bool FirmwareUi::draw()
{
    const Updater::Phase phase = m_updater->phase();
    if (m_updater->running())
    {
        drawRunning();
        return true;
    }
    if (phase == Updater::Phase::Done || phase == Updater::Phase::Failed || phase == Updater::Phase::Cancelled)
    {
        drawResult();
        return m_open;
    }
    drawChoices();
    return m_open;
}

void FirmwareUi::drawBoardList()
{
    searchField("##search", m_search, tr("desktop.firmware.search"));
    ImGui::BeginChild("boards", {0, px(190)}, ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    for (const firmware::Catalog::Group& group : m_catalog.groups(m_search))
    {
        sectionTitle(group.category);
        for (const firmware::Catalog::Board& b : group.boards)
        {
            std::string label = b.board;
            if (!m_search.empty() && !b.matchedAliases.empty())
            {
                std::string aliases;
                for (const std::string& a : b.matchedAliases)
                    aliases += (aliases.empty() ? "" : ", ") + a;
                label += "  (" + aliases + ")";
            }
            if (ImGui::Selectable((label + "##" + b.board).c_str(), b.board == m_board))
            {
                m_board = b.board;
                const auto revisions = m_catalog.revisions(b.board);
                m_revision = revisions.empty() ? std::string() : revisions.front()->revision;
                m_version.clear();
            }
        }
    }
    ImGui::EndChild();
}

void FirmwareUi::drawChoices()
{
    refreshPorts();
    if (m_load == Load::Loading && m_catalog.entries().empty())
    {
        spinner();
        ImGui::SameLine();
        ImGui::TextUnformatted(tr("firmware.loading").c_str());
    }
    else if (m_load == Load::Failed && m_catalog.entries().empty())
    {
        warningBox(tr("firmware.loadFailed") + "\n" + m_loadError);
        if (button(tr("firmware.retry"), {.small = true}))
            loadCatalog(false);
        ImGui::SameLine();
    }
    if (m_catalogOffline)
        helpText(tr("desktop.firmware.offlineCatalog"));

    // The board: the hub's own, or chosen from the list.
    const firmware::Entry* entry = selected();
    if (m_locked && entry && !m_hubKey.empty())
    {
        fieldLabel(tr("hubsDialog.board").c_str());
        ImGui::TextUnformatted((entry->board + " " + entry->revision).c_str());
        ImGui::SameLine();
        if (button(tr("firmware.changeBoard"), {.small = true}))
            m_needs.dialogs.confirm({.title = tr("firmware.changeBoardTitle"),
                                     .body = tr("firmware.changeBoardWarning", {{"board", m_board + " " + m_revision}}),
                                     .confirm = tr("firmware.changeBoardConfirm"),
                                     .danger = true},
                                    [this, self = m_self](bool yes) {
                                        if (*self && yes)
                                            m_locked = false;
                                    });
    }
    else if (!m_catalog.entries().empty())
    {
        if (!m_hubKey.empty() && !entryFor(m_catalog, m_board, m_revision) && !m_board.empty())
            helpText(tr("firmware.unknownBoard", {{"board", m_board + " " + m_revision}}));
        fieldLabel(tr("hubsDialog.board").c_str());
        drawBoardList();
        entry = selected();
    }
    if (!entry)
    {
        if (m_load == Load::Ready)
            helpText(tr("firmware.none"));
        if (button(tr("common.cancel")))
            m_open = false;
        return;
    }
    // Revision and version.
    const auto revisions = m_catalog.revisions(entry->board);
    if (revisions.size() > 1 && !m_locked)
    {
        std::vector<Option> options;
        for (const firmware::Entry* e : revisions)
            options.push_back({e->revision, e->revision});
        std::string revision = entry->revision;
        if (selectField(tr("firmware.revision").c_str(), revision, options))
        {
            m_revision = revision;
            m_version.clear();
            entry = selected();
        }
    }
    if (m_version.empty())
        m_version = entry->latestVersion;
    {
        std::vector<std::string> versions;
        for (auto it = entry->versions.rbegin(); it != entry->versions.rend(); ++it)
            versions.push_back(it->first);
        if (std::ranges::find(versions, entry->latestVersion) == versions.end())
            versions.insert(versions.begin(), entry->latestVersion);
        std::vector<std::string> labels;
        for (const std::string& v : versions)
            labels.push_back(v == entry->latestVersion ? tr("desktop.firmware.latest", {{"version", v}}) : v);
        std::vector<Option> options;
        for (std::size_t i = 0; i < versions.size(); ++i)
            options.push_back({versions[i], labels[i]});
        selectField(tr("desktop.firmware.version").c_str(), m_version, options);
    }
    if (!entry->description.empty())
        helpText(entry->description);

    // What is lost.
    ImGui::Spacing();
    checkField(tr("desktop.firmware.eraseAll").c_str(), m_eraseAll);
    helpText(tr(m_eraseAll ? "desktop.firmware.eraseAllHelp" : "desktop.firmware.dataHelp"));

    // Files from a folder (offline).
    if (m_folder)
    {
        helpText(tr("desktop.firmware.fromFolder", {{"folder", base::pathToUtf8(*m_folder)}}));
        ImGui::SameLine();
        if (button(tr("desktop.firmware.fromServer"), {.small = true}))
            m_folder.reset();
    }
    else if (button(tr("desktop.firmware.chooseFolder"), {.kind = ButtonKind::Muted, .small = true}))
        m_needs.picker.pick({.mode = PickRequest::Mode::OpenFolder, .title = tr("desktop.firmware.chooseFolder")},
                            [this, self = m_self](std::optional<fs::path> folder) {
                                if (*self && folder)
                                    m_folder = *folder;
                            });

    // Preparation and the port.
    ImGui::Spacing();
    if (!entry->prepare.empty())
        warningBox(entry->prepare);
    {
        std::vector<std::string> labels;
        std::vector<Option> options;
        for (const auto& [path, label] : m_ports)
            labels.push_back(m_newPorts.contains(path) ? tr("desktop.firmware.newPort", {{"port", label}}) : label);
        for (std::size_t i = 0; i < m_ports.size(); ++i)
            options.push_back({m_ports[i].first, labels[i]});
        if (options.empty())
            helpText(tr("desktop.firmware.noPort"));
        else if (selectField(tr("desktop.firmware.port").c_str(), m_port, options))
            m_portChosen = true;
    }
    if (ImGui::CollapsingHeader(tr("desktop.firmware.portMissing").c_str()))
    {
        helpText(tr("desktop.firmware.portHelp"));
        if (!entry->bootHint.empty())
            helpText(entry->bootHint);
    }

    // Go.
    ImGui::Spacing();
    const std::string cancel = tr("common.cancel");
    const std::string update = tr("firmware.update");
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(cancel) - buttonWidth(update) -
                         ImGui::GetStyle().ItemSpacing.x);
    if (button(cancel))
        m_open = false;
    ImGui::SameLine();
    if (button(update, {.kind = ButtonKind::Primary, .enabled = !m_port.empty()}))
        startUpdate(460800);
}

void FirmwareUi::startUpdate(int baud)
{
    const firmware::Entry* entry = selected();
    if (!entry || m_port.empty())
        return;
    // The hub on that port, connected or not: it is freed first and connected again at the end.
    std::string key = m_hubKey;
    for (const auto& s : m_needs.devices.sessions())
        if (s->linkName() == m_port)
            key = s->key();
    m_updater->start({.entry = *entry, .version = m_version, .port = m_port, .baud = baud, .eraseAll = m_eraseAll, .folder = m_folder, .hubKey = key});
}

void FirmwareUi::drawRunning()
{
    const Updater::Phase phase = m_updater->phase();
    const char* stages[] = {"", "freeing", "downloading", "checking", "writing", "restarting", "reconnecting"};
    const auto index = static_cast<std::size_t>(phase);
    ImGui::TextUnformatted(tr(std::string("desktop.firmware.phase.") + (index < std::size(stages) ? stages[index] : "")).c_str());
    const std::optional<double> f = m_updater->fraction();
    progressBar(phase == Updater::Phase::Downloading || phase == Updater::Phase::Writing ? (f ? std::optional(static_cast<float>(*f)) : std::nullopt) : std::nullopt,
                ImGui::GetContentRegionAvail().x);
    if (phase == Updater::Phase::Writing)
        helpText(tr("desktop.firmware.writingHelp"));
    if (ImGui::CollapsingHeader(tr("desktop.firmware.details").c_str()))
    {
        ImGui::BeginChild("log", {0, px(180)}, ImGuiChildFlags_Borders);
        ImGui::PushFont(fonts().code, kSmallTextSize);
        for (const std::string& line : m_updater->log())
            ImGui::TextUnformatted(line.c_str());
        ImGui::PopFont();
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2)
            ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
    }
    ImGui::Spacing();
    if (button(tr("common.cancel")))
    {
        if (phase == Updater::Phase::Writing)
            m_needs.dialogs.confirm({.title = tr("desktop.firmware.cancelTitle"), .body = tr("desktop.firmware.cancelBody"), .confirm = tr("desktop.firmware.cancelConfirm"), .danger = true},
                                    [this, self = m_self](bool yes) {
                                        if (*self && yes)
                                            m_updater->cancel();
                                    });
        else
            m_updater->cancel();
    }
}

void FirmwareUi::drawResult()
{
    const Updater::Phase phase = m_updater->phase();
    if (phase == Updater::Phase::Done)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, palette().okText);
        ImGui::TextWrapped("%s", tr("desktop.firmware.done", {{"version", m_updater->newVersion()}}).c_str());
        ImGui::PopStyleColor();
        if (!m_updater->verified())
            helpText(tr("desktop.firmware.notVerified"));
    }
    else
    {
        if (phase == Updater::Phase::Failed && m_updater->error())
            warningBox(tr(*m_updater->error()));
        else
            warningBox(tr("desktop.firmware.cancelled"));
        // It can be repeated.
        helpText(tr("desktop.firmware.repeat"));
        if (const firmware::Entry* entry = selected(); entry && !entry->bootHint.empty())
            helpText(entry->bootHint);
    }
    if (ImGui::CollapsingHeader(tr("desktop.firmware.details").c_str()))
    {
        ImGui::BeginChild("log", {0, px(160)}, ImGuiChildFlags_Borders);
        ImGui::PushFont(fonts().code, kSmallTextSize);
        for (const std::string& line : m_updater->log())
            ImGui::TextUnformatted(line.c_str());
        ImGui::PopFont();
        ImGui::EndChild();
    }
    ImGui::Spacing();
    if (phase != Updater::Phase::Done)
    {
        if (button(tr("firmware.retry")))
            startUpdate(m_updater->job().baud);
        ImGui::SameLine();
        if (button(tr("desktop.firmware.retrySlow"), {.kind = ButtonKind::Muted}))
            startUpdate(firmware::kSafeBaud);
        ImGui::SameLine();
    }
    if (button(tr("desktop.firmware.copyLog"), {.kind = ButtonKind::Muted}))
    {
        std::string text;
        for (const std::string& line : m_updater->log())
            text += line + "\n";
        ImGui::SetClipboardText(text.c_str());
    }
    ImGui::SameLine();
    if (button(tr("workspace.close"), {.kind = ButtonKind::Primary}))
    {
        m_open = false;
        // The next opening starts at the choices.
        m_updater = makeUpdater();
    }
}

// ── Offers ───────────────────────────────────────────────────────────────────────────────────

void FirmwareUi::tick(Clock::time_point now)
{
    m_updater->tick(now);
    if (!m_updater->running() && !m_open)
        checkHubs();
    checkApp();
}

void FirmwareUi::checkHubs()
{
    if (!m_needs.settings.get(settings::kFirmwareNotifications))
        return;
    std::vector<const device::Session*> fresh;
    for (const auto& s : m_needs.devices.sessions())
        if (!m_checkedSessions.contains(s->number()))
            fresh.push_back(s.get());
    if (fresh.empty())
        return;
    // The catalog once a day; offline the one from last time.
    if (m_load == Load::Idle || (m_load != Load::Loading && m_loadedAt && Clock::now() - *m_loadedAt > std::chrono::hours(24)))
    {
        loadCatalog(true);
        return;
    }
    if (m_load == Load::Loading)
        return;
    for (const device::Session* s : fresh)
    {
        m_checkedSessions.insert(s->number());
        const std::string current = s->hello().firmware;
        if (current.empty() || firmware::isDevBuild(current))
            continue;
        const firmware::Entry* entry = entryFor(m_catalog, s->hello().boardName, s->hello().boardVersion);
        if (!entry || !firmware::isNewer(entry->latestVersion, current))
            continue;
        const std::string k = boardKey(*entry);
        if (const auto skip = m_saved.skippedFirmware.find(k); skip != m_saved.skippedFirmware.end() && skip->second == entry->latestVersion)
            continue;
        if (const auto later = m_saved.laterFirmware.find(k); later != m_saved.laterFirmware.end() && nowSeconds() < later->second)
            continue;
        offerFirmware(s->key(), *entry, current);
        break; // one question at a time
    }
}

void FirmwareUi::offerFirmware(const std::string& key, const firmware::Entry& entry, const std::string& current)
{
    const std::string k = boardKey(entry);
    const std::string latest = entry.latestVersion;
    m_needs.dialogs.choose(tr("firmware.available"),
                           tr("desktop.firmware.offer",
                              {{"device", m_needs.devices.label(key)}, {"board", entry.board + " " + entry.revision}, {"current", current}, {"latest", latest}}),
                           {{"skip", tr("desktop.updates.skip"), ButtonKind::Muted},
                            {"later", tr("desktop.updates.later")},
                            {"update", tr("firmware.update"), ButtonKind::Primary}},
                           "later", [this, self = m_self, key, k, latest](std::string answer) {
                               if (!*self)
                                   return;
                               if (answer == "update")
                                   open(key);
                               else if (answer == "skip")
                                   m_saved.skippedFirmware[k] = latest;
                               else
                                   m_saved.laterFirmware[k] = nowSeconds() + kDay;
                               saveState();
                           });
}

void FirmwareUi::checkApp()
{
    if (m_appChecking || !m_needs.settings.get(settings::kAppUpdateCheck) || m_needs.appVersion.empty())
        return;
    const long long now = nowSeconds();
    if (now - m_saved.appCheckedAt < kDay || now < m_saved.laterApp)
        return;
    m_appChecking = true;
    m_saved.appCheckedAt = now;
    saveState();
    // Nothing about the user: a plain request for the latest release.
    m_threads.emplace_back([self = m_self, q = &m_needs.queue](std::stop_token stop) {
        base::Result<std::string> body =
            base::httpGet({.url = std::string(kReleasesUrl), .headers = {{"Accept", "application/vnd.github+json"}, {"User-Agent", "b2op-hub-editor"}}}, stop);
        if (stop.stop_requested())
            return;
        q->post([self, body = std::move(body)] {
            FirmwareUi* me = *self;
            if (!me)
                return;
            me->m_appChecking = false;
            if (!body)
                return;
            const Json release = Json::parse(*body, nullptr, false);
            if (!release.is_object())
                return;
            const std::string tag = release.value("tag_name", "");
            const std::string page = release.value("html_url", "");
            if (tag.empty() || !firmware::isNewer(tag, me->m_needs.appVersion) || tag == me->m_saved.skippedApp || release.value("draft", false) ||
                release.value("prerelease", false))
                return;
            // The first lines of the changes.
            std::string changes;
            int lines = 0;
            for (const std::string_view line : base::splitLines(release.value("body", "")))
                if (lines++ < 12)
                    changes += std::string(line) + "\n";
            me->m_needs.dialogs.choose(tr("desktop.updates.appTitle", {{"version", tag}}),
                                       tr("desktop.updates.appBody", {{"version", tag}, {"current", me->m_needs.appVersion}}) + (changes.empty() ? "" : "\n\n" + changes),
                                       {{"skip", tr("desktop.updates.skip"), ButtonKind::Muted},
                                        {"later", tr("desktop.updates.later")},
                                        {"open", tr("desktop.updates.open"), ButtonKind::Primary}},
                                       "later", [self, tag, page](std::string answer) {
                                           FirmwareUi* m = *self;
                                           if (!m)
                                               return;
                                           if (answer == "open" && m->m_needs.openUrl && !page.empty())
                                               m->m_needs.openUrl(page);
                                           else if (answer == "skip")
                                               m->m_saved.skippedApp = tag;
                                           else if (answer == "later")
                                               m->m_saved.laterApp = nowSeconds() + 3 * kDay;
                                           m->saveState();
                                       });
        });
    });
}

} // namespace b2op::ui
