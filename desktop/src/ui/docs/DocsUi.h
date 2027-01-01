#pragma once

#include "BlockPicture.h"
#include "DocView.h"
#include "SnippetHelp.h"
#include "docs/Library.h"
#include "lsp/Protocol.h"
#include "settings/Settings.h"
#include "ui/Dialogs.h"
#include "ui/EditorHost.h"
#include "ui/Panels.h"
#include "ui/Widgets.h"

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace b2op::ui
{

/// Documentation pages and how they are opened. Page ids are those of docs/Pages.h.
class DocsUi
{
  public:
    struct Needs
    {
        docs::Library& library;
        EditorHost& editors;
        Dialogs& dialogs;
        settings::Settings& settings;
        /// For help on the Python in pages.
        LanguageUi& language;
        /// Opens an address outside of the program.
        std::function<void(const std::string& url)> openUrl;
        /// Opens an example as a new file.
        std::function<void(const std::string& code)> openCode;
        /// Brings the documentation panel to the front.
        std::function<void()> showPanel;
    };
    explicit DocsUi(Needs needs);

    /// Shows a page: in the documentation tab used last, or in a new one.
    void open(const std::string& page, bool newTab = false, bool takeFocus = true);
    /// Shows a page as help for what the user works on, which keeps the focus: the first time
    /// beside it, later wherever the user has put that tab.
    void help(const std::string& page);
    void showPanel() { m_needs.showPanel(); }
    /// Shows the panel with the results for a text.
    void search(const std::string& query);
    /// The text search() was last called with, once.
    std::optional<std::string> takeSearch() { return std::exchange(m_search, std::nullopt); }

    /// Help for a name in Python: "hub.lcd.on". `definitions`: where a language server says it
    /// is defined. The entry's page id, or empty.
    std::string pageOf(const std::string& name, const std::vector<lsp::Location>& definitions);
    /// Shows that page, or searches for the name.
    void helpForName(const std::string& name, const std::vector<lsp::Location>& definitions);
    /// The page about a type of block, or empty.
    std::string blockPage(const std::string& type);
    /// Shows a page from the table for context help, else `otherwise`.
    void helpFor(docs::HelpTable::Pages docs::HelpTable::* table, const std::string& key, const std::string& otherwise);
    /// Once per frame: help that was asked for before the documentation was read.
    void update();

    /// What a link leads to. `newTab` counts for pages only. False: the address is a page, and
    /// the caller shows it.
    bool openOutside(const std::string& address);
    /// Follows a link in help beside code: pages open as in help().
    void follow(const std::string& address);

    /// In the language in use. Null while it is read, or when it cannot be.
    const docs::Content* content();
    /// A picture of a page, in the language in use.
    std::optional<docs::PictureFile> picture(const std::string& name, bool dark) const;
    /// The blocks of "blocks/motor-run", in the language in use; null when there are none.
    std::shared_ptr<BlockPicture> blockPicture(const std::string& name);
    LanguageUi& language() { return m_needs.language; }

    /// Of all pages, remembered in the settings.
    float zoom() const;
    /// One step larger or smaller for each.
    void zoomBy(int steps);
    void resetZoom();

    /// Says why there is no content yet.
    void drawMissing();
    unsigned revision() const { return m_needs.library.revision(); }
    void openCode(const std::string& code) { m_needs.openCode(code); }

    /// The page in the tab used last, for the panel.
    std::string currentPage() const;
    /// By a page's tab, when it has the focus.
    void used(const std::string& documentId) { m_lastTab = documentId; }
    /// Tests give their own.
    void setOpenUrl(std::function<void(const std::string& url)> open) { m_needs.openUrl = std::move(open); }

  private:
    /// Now or when the documentation has been read.
    void whenRead(std::function<void(const docs::Content& content)> then);

    Needs m_needs;
    BlockPictures m_blocks;
    std::function<void(const docs::Content& content)> m_later;
    std::optional<std::string> m_search;
    /// The tab that help() has put beside the program.
    std::string m_besideTab;
    /// Document id of the tab that shows the next page.
    std::string m_lastTab;
    int m_nextTab = 1;
};

/// A documentation page in an editor tab, with the pages before and after it.
class DocDocument final : public Document
{
  public:
    DocDocument(DocsUi& ui, int number, std::string page);
    std::string id() const override { return "docs:" + std::to_string(m_number); }
    std::string title() const override;
    const char* icon() const override;
    bool isModified() const override { return false; }
    /// The page about the name at the mouse, or the panel with the other pages.
    bool help() override;
    void draw() override;

    void go(const std::string& page);
    /// To the page before (-1) or after (1) in the history.
    void step(int direction);
    bool canStep(int direction) const;
    const std::string& page() const { return m_history[m_at].page; }
    DocView& view() { return m_view; }
    const SnippetHelp& snippets() const { return m_snippets; }

  private:
    struct Visit
    {
        std::string page;
        /// Where it was left; nothing for a new one, which starts at its anchor.
        std::optional<std::uint32_t> position;
    };
    /// Makes the page again when it or the language changed.
    void update();
    void drawToolbar();
    void handleZoom();
    void helpOn(docs::Range name);

    DocsUi& m_ui;
    int m_number;
    std::vector<Visit> m_history;
    std::size_t m_at = 0;
    /// What the view shows.
    std::optional<std::size_t> m_shown;
    unsigned m_revision = 0;
    std::string m_title;
    bool m_missing = false;
    DocView m_view;
    SnippetHelp m_snippets;
    /// Turns of the wheel that are no whole step yet, as touchpads send them.
    float m_wheel = 0;
};

/// The guides and the modules of the reference.
class DocsPanel final : public Panel
{
  public:
    explicit DocsPanel(DocsUi& ui) : m_ui(ui) {}
    std::string id() const override { return "docs"; }
    std::string title() const override;
    const char* icon() const override;
    ShellArea place() const override { return ShellArea::Primary; }
    void draw() override;

  private:
    void drawResults(const docs::Content& content);
    void drawMenu();
    void addModule(std::vector<TreeView::Row>& rows, const docs::Module& module, const docs::Reference& reference, int depth) const;

    DocsUi& m_ui;
    TreeView m_tree;
    /// Rows that are not as at the start: groups are open then, modules closed.
    std::set<std::string> m_toggled{"api:hub", "api:lpf2"};
    std::string m_page;
    std::string m_menuPage;
    std::string m_query;
    bool m_openMenu = false;
    /// What m_results are for.
    std::string m_foundQuery;
    unsigned m_foundRevision = 0;
    std::vector<docs::SearchResult> m_results;
};

} // namespace b2op::ui
