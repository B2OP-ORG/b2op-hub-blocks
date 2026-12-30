#pragma once

#include "ui/Widgets.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace b2op::ui
{

/// Questions to the user. The caller goes on at once; the answer comes to a callback, on the
/// main thread in a later frame. A dialog opened while another is open covers it.
///
/// Texts may have the inline tags of richText(). Escape and the first button cancel, Enter
/// presses the last button, which stands for the usual answer.
class Dialogs
{
  public:
    void message(std::string title, std::string body, std::function<void()> closed = {});

    struct Confirm
    {
        std::string title;
        std::string body;
        /// Empty for "OK".
        std::string confirm;
        /// For something that cannot be undone.
        bool danger = false;
    };
    void confirm(Confirm spec, std::function<void(bool confirmed)> answer);

    struct Prompt
    {
        std::string title;
        std::string body;
        std::string text;
        std::string hint;
        std::string confirm;
        /// Returns what is wrong, or an empty text.
        std::function<std::string(const std::string&)> validate;
        /// Selects a file name without its extension.
        bool selectStem = false;
    };
    /// The text without spaces around it, or nothing when cancelled.
    void prompt(Prompt spec, std::function<void(std::optional<std::string> text)> answer);

    struct ListItem
    {
        std::string value;
        std::string label;
        std::string detail;
        bool current = false;
    };
    /// Value of the chosen item, or nothing when cancelled.
    void list(std::string title, std::string body, std::vector<ListItem> items,
              std::function<void(std::optional<std::string> value)> answer);

    struct Choice
    {
        std::string value;
        std::string label;
        ButtonKind kind = ButtonKind::Default;
    };
    /// Value of the pressed button; `cancelValue` for Escape.
    void choose(std::string title, std::string body, std::vector<Choice> buttons, std::string cancelValue,
                std::function<void(std::string value)> answer);

    /// Dialog with any content. The function draws it and returns false to close it; `closed`
    /// is called then, and also after Escape.
    void custom(std::string title, float width, std::function<bool()> content, std::function<void()> closed = {});

    bool isOpen() const { return !m_stack.empty(); }
    /// Once per frame, outside of all windows.
    void draw();

  private:
    struct Dialog
    {
        int number = 0;
        std::string title;
        std::string body;
        std::vector<Choice> buttons;
        std::string cancelValue;
        std::function<void(const std::string& value, const std::string& text)> answer;

        std::optional<Prompt> prompt;
        std::vector<ListItem> items;
        std::function<bool()> custom;
        float width = 440;
        bool opened = false;
        /// A menu in it was open: Escape has closed that one.
        bool hadPopup = false;
    };

    void push(Dialog dialog);
    /// Draws the dialog at this depth and, inside it, the ones above.
    void drawLevel(std::size_t level);
    /// Value of the answer, once there is one.
    std::optional<std::string> drawContent(Dialog& dialog, bool top);

    // Pointers, because an answer may open another dialog while this one is being drawn.
    std::vector<std::unique_ptr<Dialog>> m_stack;
    std::vector<std::unique_ptr<Dialog>> m_new;
    int m_nextNumber = 1;
};

} // namespace b2op::ui
