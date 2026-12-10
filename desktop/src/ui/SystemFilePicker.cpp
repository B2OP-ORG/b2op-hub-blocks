#include "ui/SystemFilePicker.h"

#include "base/Log.h"
#include "base/Strings.h"
#include "i18n/Translations.h"

#include <SDL3/SDL.h>

#include <memory>
#include <utility>

namespace b2op::ui
{

namespace
{

/// Everything SDL needs until the user has answered, which it reports on any thread.
struct Question
{
    base::MainQueue& queue;
    PickRequest request;
    PickAnswer answer;
    /// Asks again with the built-in browser.
    std::function<void(PickRequest, PickAnswer)> failed;

    std::vector<std::string> patterns;
    std::vector<SDL_DialogFileFilter> filters;
    std::string folder;
};

void SDLCALL answered(void* data, const char* const* files, int)
{
    std::unique_ptr<Question> question(static_cast<Question*>(data));
    base::MainQueue& queue = question->queue;
    const bool failed = files == nullptr;
    if (failed)
        base::log::info("No file dialog from the system: {}", SDL_GetError());
    std::optional<std::filesystem::path> choice;
    if (!failed && files[0])
        choice = base::pathFromUtf8(files[0]);
    queue.post([question = std::move(question), failed, choice = std::move(choice)]() mutable {
        if (failed)
            question->failed(std::move(question->request), std::move(question->answer));
        else
            question->answer(std::move(choice));
    });
}

} // namespace

void SystemFilePicker::pick(PickRequest request, PickAnswer answer)
{
    if (m_unavailable)
    {
        m_fallback.pick(std::move(request), std::move(answer));
        return;
    }
    auto question = std::unique_ptr<Question>(new Question{m_queue,
                                                           std::move(request),
                                                           std::move(answer),
                                                           [this](PickRequest again, PickAnswer to) {
                                                               m_unavailable = true;
                                                               m_fallback.pick(std::move(again), std::move(to));
                                                           },
                                                           {},
                                                           {},
                                                           {}});
    Question& q = *question;
    q.patterns.reserve(q.request.filters.size()); // SDL gets pointers into it
    for (const PickRequest::Filter& filter : q.request.filters)
    {
        std::string pattern;
        for (const std::string& extension : filter.extensions)
            pattern += (pattern.empty() ? "" : ";") + extension;
        q.patterns.push_back(pattern.empty() ? "*" : pattern);
        q.filters.push_back({filter.name.c_str(), q.patterns.back().c_str()});
    }
    q.folder = base::pathToUtf8(q.request.mode == PickRequest::Mode::SaveFile
                                    ? q.request.folder / base::pathFromUtf8(q.request.fileName)
                                    : q.request.folder);

    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, m_window());
    if (!q.filters.empty())
    {
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, q.filters.data());
        SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, static_cast<Sint64>(q.filters.size()));
    }
    if (!q.folder.empty())
        SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_LOCATION_STRING, q.folder.c_str());
    if (!q.request.title.empty())
        SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, q.request.title.c_str());
    const SDL_FileDialogType type = q.request.mode == PickRequest::Mode::OpenFolder ? SDL_FILEDIALOG_OPENFOLDER
                                    : q.request.mode == PickRequest::Mode::SaveFile ? SDL_FILEDIALOG_SAVEFILE
                                                                                    : SDL_FILEDIALOG_OPENFILE;
    SDL_ShowFileDialogWithProperties(type, answered, question.release(), properties);
    SDL_DestroyProperties(properties);
}

} // namespace b2op::ui
