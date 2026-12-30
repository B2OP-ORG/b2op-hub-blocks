#include "Assist.h"

#include "CodeEditor.h"
#include "CodeTheme.h"
#include "LanguageUi.h"
#include "docs/DocsUi.h"
#include "Markdown.h"
#include "i18n/Translations.h"
#include "ui/Look.h"
#include "ui/Notices.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>

namespace b2op::ui
{

using namespace std::chrono_literals;
using i18n::tr;
using Status = lsp::LanguageService::Status;

namespace
{

std::string_view base_trim(std::string_view text)
{
    while (!text.empty() && text.front() == ' ')
        text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ')
        text.remove_suffix(1);
    return text;
}

std::string lower(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

/// How well `word` matches a name: 0 not at all, 3 same start and case, 2 same start, 1 the
/// letters in order.
int matchScore(std::string_view name, std::string_view word)
{
    if (word.empty())
        return 2;
    if (name.starts_with(word))
        return 3;
    const std::string n = lower(name);
    const std::string w = lower(word);
    if (n.starts_with(w))
        return 2;
    std::size_t at = 0;
    for (const char c : w)
    {
        at = n.find(c, at);
        if (at == std::string::npos)
            return 0;
        ++at;
    }
    return w.front() == n.front() ? 1 : 0;
}

const char* kindName(lsp::CompletionKind kind)
{
    using K = lsp::CompletionKind;
    switch (kind)
    {
    case K::Method:
    case K::Function:
    case K::Constructor:
        return "ƒ";
    case K::Class:
    case K::Interface:
    case K::Struct:
        return "C";
    case K::Module:
        return "M";
    case K::Keyword:
        return "K";
    case K::Constant:
    case K::EnumMember:
        return "π";
    case K::Property:
    case K::Field:
        return "·";
    default:
        break;
    }
    return "•";
}

} // namespace

EditorAssist::EditorAssist(LanguageUi& ui, CodeEditor& editor) : m_ui(ui), m_editor(editor)
{
    m_editor.onCompletion = [this](lsp::Position at, const std::string& word, bool trigger) { complete(at, word, trigger); };
    m_editor.onAccepted = [this](std::size_t index) { accepted(index); };
    m_editor.onHover = [this](lsp::Position at) { return hover(at); };
    m_editor.hoverContent = [this](lsp::Position) {
        if (!m_hover)
            return;
        markdownView(m_hover->text, std::min(px(560), ImGui::GetMainViewport()->Size.x * 0.6f));
        if (!m_hoverPage.empty() && ImGui::TextLink(tr("desktop.docs.more").c_str()))
        {
            m_ui.docs()->help(m_hoverPage);
            m_hover.reset();
            ImGui::CloseCurrentPopup();
        }
    };
    m_editor.onControlClick = [this](lsp::Position at) {
        m_editor.setCursor(at);
        goToDefinition();
    };
    m_editor.contextMenu = [this](lsp::Position at) {
        const bool ok = ready();
        if (m_ui.docs() && ImGui::MenuItem(tr("desktop.docs.command").c_str(), "F1"))
        {
            m_editor.setCursor(at);
            showHelp();
        }
        if (ImGui::MenuItem(tr("desktop.editor.goToDefinition").c_str(), "F12", false, ok))
        {
            m_editor.setCursor(at);
            goToDefinition();
        }
        if (ImGui::MenuItem(tr("desktop.editor.findReferences").c_str(), "Shift+F12", false, ok))
        {
            m_editor.setCursor(at);
            findReferences();
        }
        if (ImGui::MenuItem(tr("desktop.editor.rename").c_str(), "F2", false, ok && !m_editor.options().readOnly))
        {
            m_editor.setCursor(at);
            startRename();
        }
    };
}

EditorAssist::~EditorAssist()
{
    lsp::LanguageService& s = m_ui.service();
    for (const int id : {m_completionRequest, m_hoverRequest, m_hoverPlaceRequest, m_signatureRequest, m_tokensRequest})
        s.cancel(id);
    m_editor.onCompletion = nullptr;
    m_editor.onAccepted = nullptr;
    m_editor.onHover = nullptr;
    m_editor.hoverContent = nullptr;
    m_editor.onControlClick = nullptr;
    m_editor.contextMenu = nullptr;
}

void EditorAssist::setFile(std::filesystem::path file, std::function<std::string()> serverText)
{
    m_file = std::move(file);
    m_serverText = std::move(serverText);
    m_diagnosticsRevision = ~0u;
    m_tokensVersion = -1;
    m_list.reset();
}

bool EditorAssist::ready() const
{
    return m_ui.service().status() == Status::Ready && m_ui.service().text(m_file) != nullptr;
}

lsp::Range EditorAssist::toEditor(lsp::Range r) const
{
    const auto shift = [&](lsp::Position p) {
        return p.line >= m_hidden ? lsp::Position{p.line - m_hidden, p.column} : lsp::Position{0, 0};
    };
    return {shift(r.start), shift(r.end)};
}

void EditorAssist::pushText()
{
    if (m_serverText)
        m_ui.service().setText(m_file, m_serverText());
}

// ── Completion ───────────────────────────────────────────────────────────────────────────────

void EditorAssist::complete(lsp::Position at, const std::string& word, bool trigger)
{
    m_word = word;
    if (!ready())
    {
        m_editor.setSuggestions({});
        return;
    }
    const lsp::Position start{at.line, at.column - std::min(at.column, lsp::codePointCount(word))};
    if (m_list && m_listStart == start && !m_list->incomplete)
    {
        showCompletion();
        return;
    }
    pushText();
    lsp::LanguageService& s = m_ui.service();
    s.cancel(m_completionRequest);
    m_list.reset();
    m_completionRequest = s.complete(
        m_file, toServer(at),
        [this, start](lsp::CompletionList list) {
            m_completionRequest = 0;
            m_list = std::move(list);
            m_listStart = start;
            showCompletion();
        },
        trigger ? std::string(".") : std::string());
    if (m_completionRequest == 0)
        m_editor.setSuggestions({});
}

void EditorAssist::showCompletion()
{
    m_shown.clear();
    m_resolving.reset();
    if (!m_list)
        return;
    struct Ranked
    {
        std::size_t index;
        int score;
    };
    std::vector<Ranked> ranked;
    for (std::size_t i = 0; i < m_list->items.size(); ++i)
    {
        const lsp::CompletionItem& item = m_list->items[i];
        const int score = matchScore(item.filterText.empty() ? item.label : item.filterText, m_word);
        if (score > 0)
            ranked.push_back({i, score});
    }
    std::ranges::stable_sort(ranked, [&](const Ranked& a, const Ranked& b) {
        if (a.score != b.score)
            return a.score > b.score;
        const lsp::CompletionItem& x = m_list->items[a.index];
        const lsp::CompletionItem& y = m_list->items[b.index];
        const std::string& sx = x.sortText.empty() ? x.label : x.sortText;
        const std::string& sy = y.sortText.empty() ? y.label : y.sortText;
        return sx < sy;
    });
    if (ranked.size() > 200)
        ranked.resize(200);
    std::vector<CodeEditor::Suggestion> suggestions;
    for (const Ranked& r : ranked)
    {
        const lsp::CompletionItem& item = m_list->items[r.index];
        m_shown.push_back(r.index);
        std::string text = item.edit ? item.edit->newText : !item.insertText.empty() ? item.insertText : item.label;
        std::string label = std::string(kindName(item.kind)) + "  " + item.label;
        // Only hints like "(import hub)"; signatures are in the details beside the list.
        if (item.labelDetail.find("import") != std::string::npos)
            label += "  " + std::string(base_trim(item.labelDetail));
        suggestions.push_back({std::move(text), std::move(label)});
    }
    m_editor.setSuggestions(suggestions);
}

void EditorAssist::accepted(std::size_t index)
{
    if (!m_list || index >= m_shown.size())
        return;
    const lsp::CompletionItem& item = m_list->items[m_shown[index]];
    if (!item.additionalEdits.empty())
    {
        // e.g. an import added at the top for a name from another module
        std::vector<lsp::TextEdit> edits;
        for (lsp::TextEdit e : item.additionalEdits)
        {
            if (e.range.start.line < m_hidden)
                continue;
            e.range = toEditor(e.range);
            edits.push_back(std::move(e));
        }
        m_editor.applyEdits(std::move(edits));
    }
    m_list.reset();
    // A function was chosen: its parameters come next.
    if (item.kind == lsp::CompletionKind::Function || item.kind == lsp::CompletionKind::Method)
        m_signature.reset();
}

void EditorAssist::drawCompletionDetails()
{
    const std::optional<CodeEditor::SuggestionView> view = m_editor.suggestionView();
    if (!view || !m_list || view->index >= m_shown.size())
        return;
    lsp::CompletionItem& item = m_list->items[m_shown[view->index]];
    if (item.documentation.empty() && item.detail.empty())
    {
        if (m_resolving != m_shown[view->index])
        {
            m_resolving = m_shown[view->index];
            const std::size_t index = *m_resolving;
            m_ui.service().resolve(m_file, item, [this, index](lsp::CompletionItem resolved) {
                if (m_list && index < m_list->items.size())
                {
                    lsp::CompletionItem& target = m_list->items[index];
                    target.documentation = resolved.documentation;
                    target.detail = resolved.detail;
                    if (target.additionalEdits.empty())
                        target.additionalEdits = resolved.additionalEdits;
                }
            });
        }
        return;
    }
    const float width = px(380);
    const ImVec2 viewport = ImGui::GetMainViewport()->Size;
    ImVec2 at{view->position.x + view->size.x + px(4), view->position.y};
    if (at.x + width > viewport.x)
        at.x = std::max(0.0f, view->position.x - width - px(4));
    ImGui::SetNextWindowPos(at);
    ImGui::SetNextWindowSizeConstraints({width, 0}, {width, view->size.y * 2});
    ImGui::PushStyleColor(ImGuiCol_PopupBg, codeTheme().widgetBackground);
    if (ImGui::BeginTooltip())
    {
        if (!item.detail.empty())
        {
            ImGui::PushFont(fonts().code, 0);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - px(16));
            ImGui::TextUnformatted(item.detail.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
        if (!item.documentation.empty())
        {
            if (!item.detail.empty())
                ImGui::Separator();
            markdownView(item.documentation, width - px(16));
        }
        ImGui::EndTooltip();
    }
    ImGui::PopStyleColor();
}

// ── Hover ────────────────────────────────────────────────────────────────────────────────────

bool EditorAssist::hover(lsp::Position at)
{
    const lsp::Range word = m_editor.wordRange(at);
    if (word.start == word.end || !ready())
        return false;
    const auto now = std::chrono::steady_clock::now();
    if (!(word == m_hoverWord))
    {
        m_hoverWord = word;
        m_hoverSince = now;
        m_hoverAsked = false;
        m_hover.reset();
        m_hoverPage.clear();
        m_ui.service().cancel(m_hoverRequest);
        m_ui.service().cancel(m_hoverPlaceRequest);
        m_hoverRequest = 0;
        m_hoverPlaceRequest = 0;
    }
    if (!m_hoverAsked && now - m_hoverSince > 300ms)
    {
        m_hoverAsked = true;
        m_hoverRequest = m_ui.service().hover(m_file, toServer(at), [this, word](std::optional<lsp::Hover> h) {
            m_hoverRequest = 0;
            if (word == m_hoverWord)
                m_hover = std::move(h);
        });
        if (m_ui.docs())
            m_hoverPlaceRequest = m_ui.service().definition(
                m_file, toServer(at), [this, word, name = m_editor.nameAt(at)](const std::vector<lsp::Location>& places) {
                    m_hoverPlaceRequest = 0;
                    if (word == m_hoverWord)
                        m_hoverPage = m_ui.docs()->pageOf(name, places);
                });
    }
    return m_hover.has_value();
}

// ── Parameter hints ──────────────────────────────────────────────────────────────────────────

void EditorAssist::triggerParameterHints()
{
    if (m_parameterHints)
        requestSignature();
}

void EditorAssist::requestSignature()
{
    if (!ready())
        return;
    pushText();
    lsp::LanguageService& s = m_ui.service();
    s.cancel(m_signatureRequest);
    const std::size_t line = m_editor.cursor().line;
    m_signatureRequest = s.signatureHelp(m_file, toServer(m_editor.cursor()), [this, line](std::optional<lsp::SignatureHelp> h) {
        m_signatureRequest = 0;
        m_signature = std::move(h);
        m_signatureLine = line;
    });
}

void EditorAssist::drawSignature()
{
    if (!m_signature || m_signature->signatures.empty())
        return;
    if (m_editor.cursor().line != m_signatureLine || ImGui::IsKeyPressed(ImGuiKey_Escape) || !m_editor.isFocused())
    {
        m_signature.reset();
        return;
    }
    const lsp::SignatureHelp& help = *m_signature;
    const lsp::SignatureInfo& signature = help.signatures[help.activeSignature];
    const std::size_t active = signature.activeParameter.value_or(help.activeParameter);
    const ImVec2 cursor = m_editor.screenPosition(m_editor.cursor());
    ImGui::SetNextWindowPos({cursor.x, cursor.y - px(4)}, ImGuiCond_Always, {0, 1});
    ImGui::SetNextWindowSizeConstraints({0, 0}, {px(640), FLT_MAX});
    ImGui::PushStyleColor(ImGuiCol_PopupBg, codeTheme().widgetBackground);
    if (ImGui::BeginTooltip())
    {
        if (help.signatures.size() > 1)
        {
            ImGui::TextDisabled("%zu/%zu", help.activeSignature + 1, help.signatures.size());
            ImGui::SameLine();
        }
        // The label with the active parameter in bold.
        ImGui::PushFont(fonts().code, 0);
        const std::string& label = signature.label;
        const ImU32 normal = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 strong = codeTheme().tokens[static_cast<std::size_t>(python::Token::Keyword)];
        std::size_t from = 0;
        std::size_t to = 0;
        if (active < signature.parameters.size())
        {
            from = std::min(signature.parameters[active].start, label.size());
            to = std::min(signature.parameters[active].end, label.size());
        }
        const auto part = [&](std::size_t a, std::size_t b, ImU32 colour) {
            if (a >= b)
                return;
            ImGui::PushStyleColor(ImGuiCol_Text, colour);
            ImGui::TextUnformatted(label.data() + a, label.data() + b);
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 0);
        };
        part(0, from, normal);
        part(from, to, strong);
        part(to, label.size(), normal);
        ImGui::NewLine();
        ImGui::PopFont();
        const float width = px(600);
        if (active < signature.parameters.size() && !signature.parameters[active].documentation.empty())
            markdownView(signature.parameters[active].documentation, width);
        if (!signature.documentation.empty())
        {
            // Only the first paragraph: the rest is for hover help.
            const std::string& doc = signature.documentation;
            const std::size_t end = doc.find("\n\n");
            ImGui::Separator();
            markdownView(end == std::string::npos ? doc : doc.substr(0, end), width);
        }
        ImGui::EndTooltip();
    }
    ImGui::PopStyleColor();
}

// ── Marks ────────────────────────────────────────────────────────────────────────────────────

void EditorAssist::updateMarks()
{
    lsp::LanguageService& s = m_ui.service();
    if (s.diagnosticsRevision() != m_diagnosticsRevision)
    {
        m_diagnosticsRevision = s.diagnosticsRevision();
        std::vector<lsp::Diagnostic> shown;
        if (const auto it = s.diagnostics().find(m_file.lexically_normal()); it != s.diagnostics().end())
        {
            for (lsp::Diagnostic d : it->second)
            {
                if (d.range.start.line < m_hidden)
                    continue;
                d.range = toEditor(d.range);
                shown.push_back(std::move(d));
            }
        }
        m_editor.setDiagnostics(shown);
    }
    const int version = s.version(m_file);
    if (s.status() == Status::Ready && version != m_tokensVersion)
    {
        const auto now = std::chrono::steady_clock::now();
        if (m_tokensVersion != -2)
        {
            m_tokensVersion = -2; // waiting
            m_tokensDue = now + 300ms;
        }
        else if (now >= m_tokensDue)
        {
            m_tokensVersion = version;
            s.cancel(m_tokensRequest);
            m_tokensRequest = s.semanticTokens(m_file, [this](std::vector<lsp::SemanticToken> tokens) {
                m_tokensRequest = 0;
                std::vector<lsp::SemanticToken> shifted;
                for (lsp::SemanticToken t : tokens)
                {
                    if (t.line < m_hidden)
                        continue;
                    t.line -= m_hidden;
                    shifted.push_back(t);
                }
                m_editor.setSemanticTokens(shifted, m_ui.service().semanticLegend());
            });
        }
    }
}

// ── Navigation and rename ────────────────────────────────────────────────────────────────────

void EditorAssist::goToDefinition()
{
    if (!ready())
        return;
    pushText();
    m_ui.service().definition(m_file, toServer(m_editor.cursor()), [this](std::vector<lsp::Location> found) {
        if (found.empty())
            return;
        m_ui.reveal({found.front().file, found.front().range});
    });
}

void EditorAssist::showHelp()
{
    DocsUi* docs = m_ui.docs();
    if (!docs)
        return;
    const std::string name = m_editor.nameAt(m_editor.cursor());
    if (name.empty())
    {
        docs->helpFor(&docs::HelpTable::places, "python", "guide:getting-started");
        return;
    }
    int asked = 0;
    if (ready())
    {
        pushText();
        asked = m_ui.service().definition(m_file, toServer(m_editor.cursor()),
                                          [docs, name](const std::vector<lsp::Location>& places) { docs->helpForName(name, places); });
    }
    if (asked == 0)
        docs->helpForName(name, {});
}

void EditorAssist::findReferences()
{
    if (!ready())
        return;
    pushText();
    const std::string word = m_editor.wordAt(m_editor.cursor());
    m_ui.service().references(m_file, toServer(m_editor.cursor()), [this, word](std::vector<lsp::Location> found) {
        m_ui.showReferences(word, std::move(found));
    });
}

void EditorAssist::startRename()
{
    if (!ready() || m_editor.options().readOnly)
        return;
    const lsp::Position at = m_editor.cursor();
    m_renameText = m_editor.wordAt(at);
    if (m_renameText.empty())
        return;
    m_renameAt = at;
    m_renameOpen = true;
    m_renameFocus = true;
}

void EditorAssist::drawRename()
{
    if (!m_renameOpen)
        return;
    const ImVec2 at = m_editor.screenPosition(m_editor.wordRange(m_renameAt).start);
    ImGui::SetNextWindowPos({at.x, at.y + m_editor.lineHeight()});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, codeTheme().widgetBackground);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;
    if (ImGui::Begin("##rename", nullptr, flags))
    {
        ImGui::TextDisabled("%s", tr("desktop.editor.renameHint").c_str());
        if (m_renameFocus)
        {
            ImGui::SetKeyboardFocusHere();
            m_renameFocus = false;
        }
        ImGui::SetNextItemWidth(px(260));
        ImGui::PushFont(fonts().code, 0);
        char buffer[256];
        std::snprintf(buffer, sizeof buffer, "%s", m_renameText.c_str());
        const bool enter = ImGui::InputText("##name", buffer, sizeof buffer,
                                            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        m_renameText = buffer;
        ImGui::PopFont();
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape) || (!ImGui::IsWindowFocused() && !m_renameFocus);
        if (enter && !m_renameText.empty())
        {
            m_renameOpen = false;
            pushText();
            m_ui.service().rename(m_file, toServer(m_renameAt), m_renameText, [this](base::Result<lsp::WorkspaceEdit> edit) {
                if (!edit)
                {
                    m_ui.notify(NoticeKind::Error, tr("desktop.editor.renameFailed", {{"error", tr(edit.error())}}));
                    return;
                }
                m_ui.applyEdit(*edit);
            });
            m_editor.focus();
        }
        else if (cancel)
        {
            m_renameOpen = false;
            m_editor.focus();
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

// ── Frame ────────────────────────────────────────────────────────────────────────────────────

void EditorAssist::beforeDraw()
{
    updateMarks();
}

void EditorAssist::afterDraw()
{
    // Parameter hints follow typing: '(' and ',' start them, every change updates them.
    if (m_parameterHints && m_editor.revision() != m_seenRevision)
    {
        m_seenRevision = m_editor.revision();
        const lsp::Position cursor = m_editor.cursor();
        const std::string line = m_editor.line(cursor.line);
        const std::size_t byte = lsp::offsetOf(line, {0, cursor.column});
        const char before = byte > 0 ? line[byte - 1] : '\0';
        if (before == '(' || before == ',' || m_signature)
            requestSignature();
    }
    drawSignature();
    drawCompletionDetails();
    drawRename();
}

} // namespace b2op::ui
