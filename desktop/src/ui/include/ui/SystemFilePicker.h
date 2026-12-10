#pragma once

#include "base/MainQueue.h"
#include "ui/FilePicker.h"

#include <functional>

struct SDL_Window;

namespace b2op::ui
{

/// The system's own file dialogs, through SDL: Windows' dialogs, or on Linux the desktop's
/// portal. Where there are none, another picker does the work.
class SystemFilePicker final : public FilePicker
{
  public:
    SystemFilePicker(base::MainQueue& queue, std::function<SDL_Window*()> window, FilePicker& fallback)
        : m_queue(queue), m_window(std::move(window)), m_fallback(fallback)
    {
    }
    void pick(PickRequest request, PickAnswer answer) override;

  private:
    base::MainQueue& m_queue;
    std::function<SDL_Window*()> m_window;
    FilePicker& m_fallback;
    bool m_unavailable = false;
};

} // namespace b2op::ui
