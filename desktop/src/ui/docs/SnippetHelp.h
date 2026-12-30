#pragma once

#include "DocView.h"
#include "docs/Snippets.h"
#include "editor/HoverPopup.h"
#include "lsp/Protocol.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace b2op::ui
{

class LanguageUi;

/// What the language server knows about the Python in a documentation page: colours, help under
/// the mouse, definitions. The server gets a code block when it is first seen.
class SnippetHelp
{
  public:
    SnippetHelp(LanguageUi& language, DocView& view);
    ~SnippetHelp();
    SnippetHelp(const SnippetHelp&) = delete;
    SnippetHelp& operator=(const SnippetHelp&) = delete;

    /// The view has a new page.
    void show(const docs::Document& document);
    /// After the view was drawn: asks for what is missing and shows help under the mouse.
    /// What the user did in that help is for the caller.
    DocView::Events update();
    /// Goes to where a name is defined: in the page, or in an editor.
    void goToDefinition(docs::Range name);
    /// The name with the modules and objects before it ("hub.led.setColor"), and where it is
    /// defined; without a server the places are empty.
    using Found = std::function<void(const std::string& name, const std::vector<lsp::Location>& definitions)>;
    void find(docs::Range name, Found then);

    // ── For tests ────────────────────────────────────────────────────────────────────────

    /// The help shown under the mouse.
    const std::optional<lsp::Hover>& hover() const { return m_hover; }
    const HoverPopup& popup() const { return m_popup; }

  private:
    struct Snippet
    {
        docs::Snippet code;
        /// Empty until the server knows it.
        std::filesystem::path file;
        bool isAsked = false;
        int tokensRequest = 0;
    };

    void release();
    Snippet* snippetAt(std::uint32_t place);
    /// A place of the page in the snippet's file, and back; nothing for lines of no block.
    lsp::Position toFile(const Snippet& snippet, std::uint32_t place) const;
    std::optional<std::uint32_t> toPage(const Snippet& snippet, lsp::Position at) const;
    void askColours(Snippet& snippet);
    DocView::Events updateHover();
    void askHelp(docs::Range name);
    /// With the modules and objects before it.
    std::string fullName(docs::Range name) const;

    LanguageUi& m_language;
    DocView& m_view;
    /// Document::text of the page.
    std::string m_text;
    std::map<std::uint32_t, Snippet> m_snippets;

    std::optional<docs::Range> m_hovered;
    std::chrono::steady_clock::time_point m_hoverSince;
    bool m_hoverAsked = false;
    int m_hoverRequest = 0;
    int m_hoverPlaceRequest = 0;
    int m_placeRequest = 0;
    std::optional<lsp::Hover> m_hover;
    /// Page id of the documentation about it, or empty.
    std::string m_hoverPage;
    HoverPopup m_popup;
};

} // namespace b2op::ui
