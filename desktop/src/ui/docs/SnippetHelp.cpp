#include "SnippetHelp.h"

#include "docs/DocsUi.h"
#include "editor/LanguageUi.h"
#include "editor/Markdown.h"
#include "lsp/LanguageService.h"
#include "ui/FramePacer.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>

namespace b2op::ui
{

using namespace std::chrono_literals;
using docs::Range;
using Status = lsp::LanguageService::Status;

namespace
{

constexpr auto kHoverDelay = 300ms;

std::size_t codePoints(std::string_view text)
{
    return static_cast<std::size_t>(std::ranges::count_if(text, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

bool isNameCharacter(char c)
{
    return c == '_' || static_cast<unsigned char>(c) >= 0x80 || std::isalnum(static_cast<unsigned char>(c)) != 0;
}

} // namespace

SnippetHelp::SnippetHelp(LanguageUi& language, DocView& view) : m_language(language), m_view(view)
{
    m_view.setCodeHelp([this](std::uint32_t code) { return m_snippets.contains(code); });
}

SnippetHelp::~SnippetHelp()
{
    m_view.setCodeHelp({});
    release();
}

void SnippetHelp::release()
{
    lsp::LanguageService& service = m_language.service();
    service.cancel(std::exchange(m_hoverRequest, 0));
    service.cancel(std::exchange(m_hoverPlaceRequest, 0));
    service.cancel(std::exchange(m_placeRequest, 0));
    for (const auto& [place, snippet] : m_snippets)
    {
        service.cancel(snippet.tokensRequest);
        if (!snippet.file.empty())
            m_language.removeSnippet(snippet.file);
    }
    m_snippets.clear();
    m_hovered.reset();
    m_hover.reset();
    m_hoverPage.clear();
    m_popup.close();
}

void SnippetHelp::show(const docs::Document& document)
{
    release();
    m_text = document.text;
    for (docs::Snippet& code : docs::pythonSnippets(document))
    {
        const std::uint32_t place = code.range.begin;
        m_snippets.emplace(place, Snippet{.code = std::move(code), .file = {}});
    }
}

SnippetHelp::Snippet* SnippetHelp::snippetAt(std::uint32_t place)
{
    auto next = m_snippets.upper_bound(place);
    if (next == m_snippets.begin())
        return nullptr;
    Snippet& snippet = std::prev(next)->second;
    return place < snippet.code.range.end ? &snippet : nullptr;
}

lsp::Position SnippetHelp::toFile(const Snippet& snippet, std::uint32_t place) const
{
    const std::string_view before = std::string_view(m_text).substr(snippet.code.range.begin, place - snippet.code.range.begin);
    const std::size_t line = before.rfind('\n');
    return {snippet.code.headerLines + static_cast<std::size_t>(std::ranges::count(before, '\n')),
            codePoints(line == std::string_view::npos ? before : before.substr(line + 1))};
}

std::optional<std::uint32_t> SnippetHelp::toPage(const Snippet& snippet, lsp::Position at) const
{
    std::size_t place = snippet.code.range.begin;
    if (at.line < snippet.code.headerLines)
    {
        if (at.line >= snippet.code.origins.size() || !snippet.code.origins[at.line])
            return std::nullopt;
        place = *snippet.code.origins[at.line];
    }
    else
    {
        for (std::size_t line = snippet.code.headerLines; line < at.line; ++line)
        {
            place = m_text.find('\n', place);
            if (place >= snippet.code.range.end)
                return std::nullopt;
            ++place;
        }
    }
    for (std::size_t column = 0; column < at.column && place < m_text.size() && m_text[place] != '\n'; ++column)
    {
        ++place;
        while (place < m_text.size() && (static_cast<unsigned char>(m_text[place]) & 0xC0) == 0x80)
            ++place;
    }
    return static_cast<std::uint32_t>(place);
}

void SnippetHelp::askColours(Snippet& snippet)
{
    const std::uint32_t code = snippet.code.range.begin;
    snippet.tokensRequest = m_language.service().semanticTokens(snippet.file, [this, code](const std::vector<lsp::SemanticToken>& tokens) {
        const auto found = m_snippets.find(code);
        if (found == m_snippets.end())
            return;
        Snippet& s = found->second;
        s.tokensRequest = 0;
        const lsp::SemanticLegend& legend = m_language.service().semanticLegend();
        const auto readonly = static_cast<std::size_t>(std::ranges::find(legend.modifiers, "readonly") - legend.modifiers.begin());
        std::vector<DocView::CodeMark> marks;
        for (const lsp::SemanticToken& t : tokens)
        {
            if (t.line < s.code.headerLines || t.type >= legend.types.size())
                continue;
            const std::optional<std::uint32_t> begin = toPage(s, {t.line, t.column});
            const std::optional<std::uint32_t> end = toPage(s, {t.line, t.column + t.length});
            if (begin && end)
                marks.push_back({{*begin, *end}, legend.types[t.type], readonly < legend.modifiers.size() && (t.modifiers >> readonly & 1) != 0});
        }
        m_view.setCodeMarks(code, std::move(marks));
    });
    snippet.isAsked = snippet.tokensRequest != 0;
}

DocView::Events SnippetHelp::update()
{
    for (const std::uint32_t code : m_view.visibleCodes())
    {
        const auto found = m_snippets.find(code);
        if (found == m_snippets.end())
            continue;
        Snippet& snippet = found->second;
        if (snippet.file.empty())
            snippet.file = m_language.addSnippet(snippet.code.source);
        if (!snippet.isAsked && !snippet.file.empty() && m_language.service().status() == Status::Ready)
            askColours(snippet);
    }
    return updateHover();
}

DocView::Events SnippetHelp::updateHover()
{
    const std::optional<Range> name = m_view.hoveredName();
    const bool isSame = name && m_hovered && name->begin == m_hovered->begin && name->end == m_hovered->end;
    if (m_popup.isOpen())
    {
        const DocView::Events events = m_popup.draw(isSame);
        // Other names wait until it is closed.
        if (m_popup.isOpen())
        {
            if (m_hover)
                m_popup.show(helpWithPage(m_hover->text, m_hoverPage), {});
            return events;
        }
        // Closed on its name: it stays closed there.
        m_hover.reset();
        return events;
    }
    const auto now = std::chrono::steady_clock::now();
    if (!isSame)
    {
        m_language.service().cancel(std::exchange(m_hoverRequest, 0));
        m_language.service().cancel(std::exchange(m_hoverPlaceRequest, 0));
        m_hovered = name;
        m_hoverSince = now;
        m_hoverAsked = false;
        m_hover.reset();
        m_hoverPage.clear();
    }
    if (!name)
        return {};
    if (!m_hoverAsked)
    {
        if (now - m_hoverSince < kHoverDelay)
            wantFrameIn(std::chrono::duration<double>(kHoverDelay - (now - m_hoverSince)).count());
        else
            askHelp(*name);
    }
    const std::optional<ImRect> place = m_view.rectOf(*name);
    if (m_hover && !m_hover->text.empty() && place && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        m_popup.show(helpWithPage(m_hover->text, m_hoverPage), *place);
        return m_popup.draw(true);
    }
    return {};
}

void SnippetHelp::askHelp(Range name)
{
    const Snippet* snippet = snippetAt(name.begin);
    lsp::LanguageService& service = m_language.service();
    if (!snippet || snippet->file.empty() || service.status() != Status::Ready)
        return;
    const lsp::Position at = toFile(*snippet, name.begin);
    m_hoverRequest = service.hover(snippet->file, at, [this](std::optional<lsp::Hover> hover) {
        m_hoverRequest = 0;
        m_hover = std::move(hover);
    });
    m_hoverAsked = m_hoverRequest != 0;
    if (m_hoverAsked && m_language.docs())
    {
        m_hoverPlaceRequest = service.definition(snippet->file, at, [this, full = fullName(name)](const std::vector<lsp::Location>& places) {
            m_hoverPlaceRequest = 0;
            m_hoverPage = m_language.docs()->pageOf(full, places);
        });
    }
}

void SnippetHelp::goToDefinition(Range name)
{
    const Snippet* snippet = snippetAt(name.begin);
    if (!snippet || snippet->file.empty())
        return;
    lsp::LanguageService& service = m_language.service();
    service.cancel(m_placeRequest);
    m_placeRequest = service.definition(snippet->file, toFile(*snippet, name.begin), [this, code = name.begin](const std::vector<lsp::Location>& found) {
        m_placeRequest = 0;
        const Snippet* from = snippetAt(code);
        if (found.empty() || !from)
            return;
        const lsp::Location& place = found.front();
        if (place.file.lexically_normal() != from->file)
        {
            m_language.reveal({place.file, place.range});
            return;
        }
        const std::optional<std::uint32_t> begin = toPage(*from, place.range.start);
        const std::optional<std::uint32_t> end = toPage(*from, place.range.end);
        if (begin && end)
            m_view.reveal({*begin, *end});
    });
}

std::string SnippetHelp::fullName(Range name) const
{
    std::uint32_t begin = name.begin;
    while (begin > 1 && m_text[begin - 1] == '.' && isNameCharacter(m_text[begin - 2]))
    {
        --begin;
        while (begin > 0 && isNameCharacter(m_text[begin - 1]))
            --begin;
    }
    return m_text.substr(begin, name.end - begin);
}

void SnippetHelp::find(Range name, Found then)
{
    const std::string full = fullName(name);
    const Snippet* snippet = snippetAt(name.begin);
    lsp::LanguageService& service = m_language.service();
    service.cancel(std::exchange(m_placeRequest, 0));
    if (snippet && !snippet->file.empty())
    {
        m_placeRequest = service.definition(snippet->file, toFile(*snippet, name.begin), [this, full, then](const std::vector<lsp::Location>& found) {
            m_placeRequest = 0;
            // It may show another page, which ends this function.
            const Found last = then;
            const std::string text = full;
            last(text, found);
        });
    }
    if (m_placeRequest == 0)
        then(full, {});
}

} // namespace b2op::ui
