#include "ui/FilePicker.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui.h>

#include <algorithm>
#include <memory>
#include <system_error>

namespace b2op::ui
{

namespace fs = std::filesystem;
using i18n::tr;

namespace
{

struct Entry
{
    std::string name;
    bool folder;
};

/// State of an open browser, shared by the dialog's drawing function and the question whether
/// to replace a file.
struct Browser
{
    PickRequest request;
    PickAnswer answer;
    fs::path home;
    fs::path folder;
    std::vector<Entry> entries;
    bool readable = true;
    std::string selected;
    std::string path;
    bool done = false;

    void open(const fs::path& where)
    {
        folder = where;
        path = base::pathToUtf8(where);
        selected.clear();
        entries.clear();
        std::error_code error;
        fs::directory_iterator it(where, fs::directory_options::skip_permission_denied, error);
        readable = !error;
        for (; !error && it != fs::directory_iterator(); it.increment(error))
        {
            Entry entry{base::pathToUtf8(it->path().filename()), it->is_directory(error)};
            error.clear();
            if (entry.name.starts_with('.') || (!entry.folder && !isWanted(entry.name)))
                continue;
            entries.push_back(std::move(entry));
        }
        std::ranges::sort(
            entries, [](const Entry& a, const Entry& b) { return a.folder != b.folder ? a.folder : a.name < b.name; });
    }

    bool isWanted(const std::string& name) const
    {
        if (request.mode == PickRequest::Mode::OpenFolder)
            return false;
        bool all = request.filters.empty();
        for (const PickRequest::Filter& filter : request.filters)
        {
            all |= filter.extensions.empty();
            for (const std::string& extension : filter.extensions)
                all |= name.ends_with("." + extension);
        }
        return all;
    }

    void finish(std::optional<fs::path> choice)
    {
        done = true;
        if (const PickAnswer tell = std::move(answer))
            tell(std::move(choice));
    }
};

void drawBrowser(const std::shared_ptr<Browser>& b, Dialogs& dialogs)
{
    using Mode = PickRequest::Mode;
    const fs::path current = b->folder;
    if (iconButton("up", icons::kFolderUp, tr("desktop.picker.parentFolder"), {.enabled = current.has_relative_path()}))
        b->open(current.parent_path());
    ImGui::SameLine();
    if (iconButton("home", icons::kHouse, tr("desktop.picker.home")))
        b->open(b->home);
    ImGui::SameLine();
    if (textField("##path", b->path))
    {
        std::error_code error;
        const fs::path typed = base::pathFromUtf8(b->path);
        if (typed.is_absolute() && fs::is_directory(typed, error))
            b->open(typed);
        else
            b->path = base::pathToUtf8(b->folder);
    }

    const auto chooseFile = [&](const std::string& name) {
        const fs::path file = b->folder / base::pathFromUtf8(name);
        std::error_code error;
        if (b->request.mode != Mode::SaveFile || !fs::exists(file, error))
        {
            b->finish(file);
            return;
        }
        dialogs.confirm({.title = tr("desktop.picker.replaceTitle", {{"name", name}}),
                         .body = tr("desktop.picker.replaceBody"),
                         .confirm = tr("desktop.picker.replace"),
                         .danger = true},
                        [b, file](bool replace) {
                            if (replace)
                                b->finish(file);
                        });
    };

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGui::BeginChild("entries", {0, px(300)}, ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    std::optional<fs::path> enter;
    if (!b->readable || b->entries.empty())
        emptyNote(tr(b->readable ? "desktop.picker.emptyFolder" : "desktop.picker.cannotRead"), icons::kFolder);
    for (const Entry& entry : b->entries)
    {
        RowLook look;
        look.icon = entry.folder ? icons::kFolder : icons::kFile;
        look.selected = entry.name == b->selected;
        const RowEvents events = listRow(entry.name.c_str(), entry.name, look);
        if (events.clicked)
        {
            b->selected = entry.name;
            if (!entry.folder)
                b->request.fileName = entry.name;
        }
        if (events.doubleClicked && entry.folder)
            enter = b->folder / base::pathFromUtf8(entry.name);
        else if (events.doubleClicked)
            chooseFile(entry.name);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (enter)
        b->open(*enter);

    if (b->request.mode == Mode::SaveFile)
        textField(tr("desktop.picker.fileName").c_str(), b->request.fileName, {.live = true});

    const std::string cancel = tr("common.cancel");
    const std::string choose = tr(b->request.mode == Mode::OpenFolder ? "desktop.picker.chooseFolder"
                                  : b->request.mode == Mode::SaveFile ? "desktop.picker.save"
                                                                      : "common.open");
    const bool ready = b->request.mode == Mode::OpenFolder ? b->readable : !b->request.fileName.empty();
    ImGui::Dummy({0, px(4)});
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(cancel) -
                         buttonWidth(choose) - ImGui::GetStyle().ItemSpacing.x);
    if (button(cancel))
        b->finish(std::nullopt);
    ImGui::SameLine();
    if (button(choose, {.kind = ButtonKind::Primary, .enabled = ready}))
    {
        if (b->request.mode == Mode::OpenFolder)
            b->finish(b->selected.empty() ? b->folder : b->folder / base::pathFromUtf8(b->selected));
        else
            chooseFile(b->request.fileName);
    }
}

} // namespace

void BuiltInFilePicker::pick(PickRequest request, PickAnswer answer)
{
    auto browser = std::make_shared<Browser>();
    browser->request = std::move(request);
    browser->answer = std::move(answer);
    browser->home = m_home;
    std::error_code error;
    browser->open(fs::is_directory(browser->request.folder, error) ? browser->request.folder : m_home);
    if (browser->request.mode == PickRequest::Mode::OpenFile)
        browser->request.fileName.clear();
    const std::string title = browser->request.title.empty() ? tr("common.open") : browser->request.title;
    m_dialogs.custom(
        title, 560,
        [browser, &dialogs = m_dialogs] {
            drawBrowser(browser, dialogs);
            return !browser->done;
        },
        [browser] {
            if (!browser->done)
                browser->finish(std::nullopt);
        });
}

} // namespace b2op::ui
