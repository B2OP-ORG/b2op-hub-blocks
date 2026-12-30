#include "lsp/Protocol.h"

#include <algorithm>

namespace b2op::lsp
{

namespace
{

std::size_t number(const Json& value, const char* key)
{
    const auto it = value.find(key);
    return it != value.end() && it->is_number_unsigned() ? it->get<std::size_t>()
           : it != value.end() && it->is_number_integer() ? static_cast<std::size_t>(std::max<long long>(0, it->get<long long>()))
                                                           : 0;
}

std::string text(const Json& value, const char* key)
{
    const auto it = value.find(key);
    return it != value.end() && it->is_string() ? it->get<std::string>() : std::string();
}

Position parsePosition(const Json& position, std::string_view source, Encoding encoding)
{
    const std::size_t line = number(position, "line");
    return {line, fromUnits(lineOf(source, line), number(position, "character"), encoding)};
}

std::optional<TextEdit> parseTextEdit(const Json& edit, std::string_view source, Encoding encoding)
{
    if (!edit.is_object())
        return std::nullopt;
    // InsertReplaceEdit: the insert range is what plain editors use.
    const Json& range = edit.contains("range") ? edit["range"] : edit.value("insert", Json::object());
    return TextEdit{parseRange(range, source, encoding), text(edit, "newText")};
}

std::optional<Location> parseLocation(const Json& value, const TextOf& textOf, Encoding encoding)
{
    if (!value.is_object())
        return std::nullopt;
    // Location or LocationLink.
    const bool link = value.contains("targetUri");
    const std::optional<std::filesystem::path> file = uriToPath(text(value, link ? "targetUri" : "uri"));
    if (!file)
        return std::nullopt;
    const Json& range = link ? value.value("targetSelectionRange", value.value("targetRange", Json::object()))
                             : value.value("range", Json::object());
    const std::string* source = textOf ? textOf(*file) : nullptr;
    return Location{*file, parseRange(range, source ? std::string_view(*source) : std::string_view(), encoding)};
}

Symbol parseSymbol(const Json& value, std::string_view source, Encoding encoding)
{
    Symbol symbol;
    symbol.name = text(value, "name");
    symbol.detail = text(value, "detail");
    symbol.kind = static_cast<SymbolKind>(std::clamp<std::size_t>(number(value, "kind"), 1, 26));
    if (value.contains("location")) // SymbolInformation
    {
        symbol.range = parseRange(value["location"].value("range", Json::object()), source, encoding);
        symbol.selection = symbol.range;
        return symbol;
    }
    symbol.range = parseRange(value.value("range", Json::object()), source, encoding);
    symbol.selection = parseRange(value.value("selectionRange", value.value("range", Json::object())), source, encoding);
    if (const auto children = value.find("children"); children != value.end() && children->is_array())
    {
        for (const Json& child : *children)
            symbol.children.push_back(parseSymbol(child, source, encoding));
    }
    return symbol;
}

} // namespace

Range parseRange(const Json& range, std::string_view source, Encoding encoding)
{
    if (!range.is_object())
        return {};
    return {parsePosition(range.value("start", Json::object()), source, encoding),
            parsePosition(range.value("end", Json::object()), source, encoding)};
}

Json positionToJson(Position position, std::string_view source, Encoding encoding)
{
    return {{"line", position.line}, {"character", toUnits(lineOf(source, position.line), position.column, encoding)}};
}

Json rangeToJson(const Range& range, std::string_view source, Encoding encoding)
{
    return {{"start", positionToJson(range.start, source, encoding)}, {"end", positionToJson(range.end, source, encoding)}};
}

std::string markupText(const Json& value)
{
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_object())
    {
        std::string content = text(value, "value");
        if (text(value, "kind") == "plaintext" || value.contains("language"))
        {
            // MarkedString with a language, or plain text: keep it as it is in Markdown.
            const std::string language = text(value, "language");
            return language.empty() ? content : "```" + language + "\n" + content + "\n```";
        }
        return content;
    }
    if (value.is_array())
    {
        std::string all;
        for (const Json& part : value)
        {
            if (!all.empty())
                all += "\n\n";
            all += markupText(part);
        }
        return all;
    }
    return {};
}

std::vector<Diagnostic> parseDiagnostics(const Json& list, std::string_view source, Encoding encoding)
{
    std::vector<Diagnostic> result;
    if (!list.is_array())
        return result;
    for (const Json& d : list)
    {
        if (!d.is_object())
            continue;
        Diagnostic diagnostic;
        diagnostic.range = parseRange(d.value("range", Json::object()), source, encoding);
        diagnostic.severity = static_cast<Severity>(std::clamp<std::size_t>(number(d, "severity") ? number(d, "severity") : 1, 1, 4));
        diagnostic.message = text(d, "message");
        if (const auto code = d.find("code"); code != d.end())
            diagnostic.code = code->is_string() ? code->get<std::string>() : code->dump();
        diagnostic.source = text(d, "source");
        if (const auto tags = d.find("tags"); tags != d.end() && tags->is_array())
        {
            for (const Json& tag : *tags)
            {
                diagnostic.unnecessary = diagnostic.unnecessary || tag == 1;
                diagnostic.deprecated = diagnostic.deprecated || tag == 2;
            }
        }
        result.push_back(std::move(diagnostic));
    }
    return result;
}

CompletionItem parseCompletionItem(const Json& item, std::string_view source, Encoding encoding)
{
    CompletionItem c;
    c.label = text(item, "label");
    if (const auto details = item.find("labelDetails"); details != item.end() && details->is_object())
        c.labelDetail = text(*details, "detail") + text(*details, "description");
    c.detail = text(item, "detail");
    c.documentation = markupText(item.value("documentation", Json()));
    c.kind = static_cast<CompletionKind>(std::clamp<std::size_t>(number(item, "kind") ? number(item, "kind") : 1, 1, 25));
    c.insertText = text(item, "insertText");
    c.filterText = text(item, "filterText");
    c.sortText = text(item, "sortText");
    if (const auto edit = item.find("textEdit"); edit != item.end())
        c.edit = parseTextEdit(*edit, source, encoding);
    if (const auto edits = item.find("additionalTextEdits"); edits != item.end() && edits->is_array())
    {
        for (const Json& e : *edits)
        {
            if (std::optional<TextEdit> edit = parseTextEdit(e, source, encoding))
                c.additionalEdits.push_back(std::move(*edit));
        }
    }
    c.deprecated = item.value("deprecated", false);
    if (const auto tags = item.find("tags"); tags != item.end() && tags->is_array())
        c.deprecated = c.deprecated || std::ranges::find(*tags, Json(1)) != tags->end();
    c.raw = item;
    return c;
}

CompletionList parseCompletion(const Json& result, std::string_view source, Encoding encoding)
{
    CompletionList list;
    const Json* items = &result;
    if (result.is_object())
    {
        list.incomplete = result.value("isIncomplete", false);
        const auto it = result.find("items");
        if (it == result.end())
            return list;
        items = &*it;
    }
    if (!items->is_array())
        return list;
    list.items.reserve(items->size());
    for (const Json& item : *items)
    {
        if (item.is_object())
            list.items.push_back(parseCompletionItem(item, source, encoding));
    }
    return list;
}

std::optional<Hover> parseHover(const Json& result, std::string_view source, Encoding encoding)
{
    if (!result.is_object())
        return std::nullopt;
    Hover hover{markupText(result.value("contents", Json())), std::nullopt};
    if (const auto range = result.find("range"); range != result.end() && range->is_object())
        hover.range = parseRange(*range, source, encoding);
    if (hover.text.empty())
        return std::nullopt;
    return hover;
}

std::optional<SignatureHelp> parseSignatureHelp(const Json& result)
{
    if (!result.is_object())
        return std::nullopt;
    SignatureHelp help;
    help.activeSignature = number(result, "activeSignature");
    help.activeParameter = number(result, "activeParameter");
    for (const Json& s : result.value("signatures", Json::array()))
    {
        SignatureInfo info;
        info.label = text(s, "label");
        info.documentation = markupText(s.value("documentation", Json()));
        if (s.contains("activeParameter") && s["activeParameter"].is_number())
            info.activeParameter = number(s, "activeParameter");
        for (const Json& p : s.value("parameters", Json::array()))
        {
            ParameterInfo parameter;
            parameter.documentation = markupText(p.value("documentation", Json()));
            const Json label = p.value("label", Json());
            if (label.is_array() && label.size() == 2)
            {
                // Offsets in UTF-16 units of the label → bytes.
                const std::size_t from = label[0].get<std::size_t>();
                const std::size_t to = label[1].get<std::size_t>();
                parameter.start = offsetOf(info.label, {0, fromUnits(info.label, from, Encoding::Utf16)});
                parameter.end = offsetOf(info.label, {0, fromUnits(info.label, to, Encoding::Utf16)});
            }
            else if (label.is_string())
            {
                const std::size_t at = info.label.find(label.get<std::string>());
                if (at != std::string::npos)
                {
                    parameter.start = at;
                    parameter.end = at + label.get<std::string>().size();
                }
            }
            info.parameters.push_back(std::move(parameter));
        }
        help.signatures.push_back(std::move(info));
    }
    if (help.signatures.empty())
        return std::nullopt;
    help.activeSignature = std::min(help.activeSignature, help.signatures.size() - 1);
    return help;
}

std::vector<Location> parseLocations(const Json& result, const TextOf& textOf, Encoding encoding)
{
    std::vector<Location> locations;
    if (result.is_object())
    {
        if (std::optional<Location> l = parseLocation(result, textOf, encoding))
            locations.push_back(std::move(*l));
    }
    else if (result.is_array())
    {
        for (const Json& item : result)
        {
            if (std::optional<Location> l = parseLocation(item, textOf, encoding))
                locations.push_back(std::move(*l));
        }
    }
    return locations;
}

std::vector<Symbol> parseSymbols(const Json& result, std::string_view source, Encoding encoding)
{
    std::vector<Symbol> symbols;
    if (!result.is_array())
        return symbols;
    for (const Json& item : result)
    {
        if (item.is_object())
            symbols.push_back(parseSymbol(item, source, encoding));
    }
    return symbols;
}

WorkspaceEdit parseWorkspaceEdit(const Json& result, const TextOf& textOf, Encoding encoding)
{
    WorkspaceEdit edit;
    if (!result.is_object())
        return edit;
    const auto add = [&](const std::string& uri, const Json& edits) {
        const std::optional<std::filesystem::path> file = uriToPath(uri);
        if (!file || !edits.is_array())
            return;
        const std::string* source = textOf ? textOf(*file) : nullptr;
        const std::string_view sourceText = source ? std::string_view(*source) : std::string_view();
        for (const Json& e : edits)
        {
            if (std::optional<TextEdit> t = parseTextEdit(e, sourceText, encoding))
                edit.files[*file].push_back(std::move(*t));
        }
    };
    if (const auto changes = result.find("changes"); changes != result.end() && changes->is_object())
    {
        for (const auto& [uri, edits] : changes->items())
            add(uri, edits);
    }
    if (const auto documents = result.find("documentChanges"); documents != result.end() && documents->is_array())
    {
        for (const Json& change : *documents)
        {
            if (change.contains("textDocument"))
                add(text(change["textDocument"], "uri"), change.value("edits", Json::array()));
        }
    }
    return edit;
}

std::vector<SemanticToken> parseSemanticTokens(const Json& result, std::string_view source, Encoding encoding)
{
    std::vector<SemanticToken> tokens;
    if (!result.is_object() || !result.contains("data") || !result["data"].is_array())
        return tokens;
    const Json& data = result["data"];
    std::size_t line = 0;
    std::size_t start = 0;
    std::string_view lineText = lineOf(source, 0);
    for (std::size_t i = 0; i + 5 <= data.size(); i += 5)
    {
        const std::size_t deltaLine = data[i].get<std::size_t>();
        const std::size_t deltaStart = data[i + 1].get<std::size_t>();
        if (deltaLine > 0)
        {
            line += deltaLine;
            start = deltaStart;
            lineText = lineOf(source, line);
        }
        else
            start += deltaStart;
        const std::size_t length = data[i + 2].get<std::size_t>();
        const std::size_t column = fromUnits(lineText, start, encoding);
        const std::size_t end = fromUnits(lineText, start + length, encoding);
        tokens.push_back({line, column, end - column, data[i + 3].get<std::uint32_t>(), data[i + 4].get<std::uint32_t>()});
    }
    return tokens;
}

} // namespace b2op::lsp
