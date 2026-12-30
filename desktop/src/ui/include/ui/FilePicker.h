#pragma once

#include "ui/Dialogs.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace b2op::ui
{

/// What to ask for.
struct PickRequest
{
    enum class Mode
    {
        OpenFile,
        OpenFolder,
        SaveFile,
    };
    Mode mode = Mode::OpenFile;
    /// Name of the dialog where the system shows one.
    std::string title;
    struct Filter
    {
        /// "Python files"
        std::string name;
        /// Extensions without the dot; empty for all files.
        std::vector<std::string> extensions;
    };
    std::vector<Filter> filters;
    /// Where to start, or empty.
    std::filesystem::path folder;
    /// Suggestion for SaveFile.
    std::string fileName;
};
using PickAnswer = std::function<void(std::optional<std::filesystem::path> choice)>;

/// Asks for a file or folder. The answer comes later, on the main thread; nothing means
/// cancelled.
class FilePicker
{
  public:
    virtual ~FilePicker() = default;
    virtual void pick(PickRequest request, PickAnswer answer) = 0;
};

/// A simple folder browser in our own window, for systems without a dialog of their own.
class BuiltInFilePicker final : public FilePicker
{
  public:
    BuiltInFilePicker(Dialogs& dialogs, std::filesystem::path home) : m_dialogs(dialogs), m_home(std::move(home)) {}
    void pick(PickRequest request, PickAnswer answer) override;

  private:
    Dialogs& m_dialogs;
    std::filesystem::path m_home;
};

} // namespace b2op::ui
