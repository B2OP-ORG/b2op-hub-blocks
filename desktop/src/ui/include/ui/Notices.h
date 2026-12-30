#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace b2op::ui
{

enum class NoticeKind
{
    Info,
    Success,
    Warning,
    Error,
};

/// A long operation, shown with its progress until every copy of the pointer is gone. Use it
/// on the main thread only; workers report through the MainQueue.
class Progress
{
  public:
    explicit Progress(std::string title) : m_title(std::move(title)) {}

    void setTitle(std::string title) { m_title = std::move(title); }
    /// Muted text below the title: the current file, a speed.
    void setDetail(std::string detail) { m_detail = std::move(detail); }
    /// 0 to 1. Without it the bar moves to and fro.
    void setFraction(std::optional<float> fraction) { m_fraction = fraction; }
    /// Shows a button. The operation decides when it really ends.
    void setCancel(std::function<void()> cancel) { m_cancel = std::move(cancel); }
    bool isCancelled() const { return m_cancelled; }

  private:
    friend class Notices;
    std::string m_title;
    std::string m_detail;
    std::optional<float> m_fraction;
    std::function<void()> m_cancel;
    bool m_cancelled = false;
};

/// Short messages in the corner, and the progress of long operations above them.
class Notices
{
  public:
    /// Errors stay until they are dismissed, the others go after some seconds. The same text
    /// again renews the old message.
    void show(NoticeKind kind, std::string text);
    std::shared_ptr<Progress> startProgress(std::string title);

    bool empty() const { return m_notices.empty() && m_progress.empty(); }
    std::size_t count() const { return m_notices.size(); }
    /// Once per frame, outside of all windows.
    void draw();

  private:
    struct Notice
    {
        int number;
        NoticeKind kind;
        std::string text;
        /// Seconds left; not counted down under the mouse.
        double left;
    };

    std::vector<Notice> m_notices;
    std::vector<std::weak_ptr<Progress>> m_progress;
    int m_nextNumber = 1;
};

} // namespace b2op::ui
