#pragma once

#include "undo/Store.h"
#include "ui/Dialogs.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::ui
{

/// Something open in an editor tab.
class Document
{
  public:
    virtual ~Document() = default;
    Document() = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    /// Stable while the document is open, e.g. its path.
    virtual std::string id() const = 0;
    virtual std::string title() const = 0;
    virtual const char* icon() const = 0;
    /// Shows a dot on its tab.
    virtual bool isModified() const = 0;
    /// Closing it would lose something. Documents that save themselves never ask.
    virtual bool asksBeforeClosing() const { return isModified(); }
    virtual void draw() = 0;
    /// Each frame its tab is behind another one (draw() is not called then).
    virtual void hidden() {}
    /// Items of the menu its tab opens on a right click; none: no menu.
    virtual bool hasTabMenu() const { return false; }
    virtual void drawTabMenu() {}
    /// What the undo command acts on while this has the focus; null: nothing.
    virtual std::shared_ptr<undo::Scope> undoScope() { return nullptr; }
};

/// The open documents: one window for each, docked in the middle of the main window.
class EditorHost
{
  public:
    EditorHost(Dialogs& dialogs, undo::Store& undo) : m_dialogs(dialogs), m_undo(undo) {}

    /// Shows the document; one with the same id is brought to the front instead. Without
    /// `takeFocus` the keyboard stays where it is.
    void open(std::unique_ptr<Document> document, bool takeFocus = true);
    /// Asks first if there are changes.
    void close(std::string_view id);
    /// Without asking.
    void discard(std::string_view id);
    bool has(std::string_view id) const;
    Document* document(std::string_view id) const;
    std::vector<Document*> documents() const;
    /// Whether the program may end: asks if there are changes. `quit` is called if yes.
    void requestQuit(std::function<void()> quit);

    /// The document that was used last, or null.
    Document* active() const;
    void activate(std::string_view id, bool takeFocus = true);
    /// Next or previous in the order of opening, around the end.
    void activateNext(int direction);

    std::size_t count() const { return m_editors.size(); }
    /// Documents that ask before closing.
    std::size_t modifiedCount() const;

    /// Once per frame. New windows go to the dock node `node`.
    void draw(unsigned node);

  private:
    struct Editor
    {
        std::unique_ptr<Document> document;
        bool focus = true;
        /// To the front of its tab bar, without the focus.
        bool front = false;
        bool isNew = true;
        /// Had the focus in the last frame.
        bool hasFocus = false;
        /// When it had the focus; larger is later.
        unsigned used = 0;
    };
    std::vector<Editor>::iterator find(std::string_view id);
    void remove(std::string_view id, bool focusNext);

    Dialogs& m_dialogs;
    undo::Store& m_undo;
    std::vector<Editor> m_editors;
    unsigned m_clock = 0;
    bool m_asking = false;
};

/// Plain text without a file. Stands in until there are real editors.
class TextDocument final : public Document
{
  public:
    explicit TextDocument(int number) : m_number(number) {}
    std::string id() const override { return "text:" + std::to_string(m_number); }
    std::string title() const override;
    const char* icon() const override;
    bool isModified() const override { return !m_text.empty(); }
    void draw() override;

    const std::string& text() const { return m_text; }

  private:
    int m_number;
    std::string m_text;
};

} // namespace b2op::ui
