#pragma once

#include "base/Json.h"
#include "lsp/Text.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

// What the server answers, in the editor's terms: positions in code points, files as paths.
namespace b2op::lsp
{

using Json = base::Json;

/// Text of a file at a path, to convert the server's positions in it. Null: not known.
using TextOf = std::function<const std::string*(const std::filesystem::path&)>;

enum class Severity
{
    Error = 1,
    Warning = 2,
    Information = 3,
    Hint = 4,
};

struct Diagnostic
{
    Range range;
    Severity severity = Severity::Error;
    std::string message;
    std::string code;
    std::string source;
    /// Shown faded (unused code) or struck through (deprecated).
    bool unnecessary = false;
    bool deprecated = false;
};

struct TextEdit
{
    Range range;
    std::string newText;
};

struct Location
{
    std::filesystem::path file;
    Range range;
};

/// CompletionItemKind of the protocol.
enum class CompletionKind
{
    Text = 1, Method, Function, Constructor, Field, Variable, Class, Interface, Module, Property, Unit, Value,
    Enum, Keyword, Snippet, Color, File, Reference, Folder, EnumMember, Constant, Struct, Event, Operator,
    TypeParameter,
};

struct CompletionItem
{
    std::string label;
    /// e.g. "(import hub.audio)"
    std::string labelDetail;
    std::string detail;
    /// Markdown.
    std::string documentation;
    CompletionKind kind = CompletionKind::Text;
    std::string insertText;
    std::string filterText;
    std::string sortText;
    std::optional<TextEdit> edit;
    std::vector<TextEdit> additionalEdits;
    bool deprecated = false;
    /// For completionItem/resolve.
    Json raw;
};

struct CompletionList
{
    std::vector<CompletionItem> items;
    /// More typing must ask again instead of filtering this list.
    bool incomplete = false;
};

struct Hover
{
    /// Markdown.
    std::string text;
    std::optional<Range> range;
};

struct ParameterInfo
{
    /// Byte range of the parameter in the signature's label.
    std::size_t start = 0;
    std::size_t end = 0;
    std::string documentation;
};

struct SignatureInfo
{
    std::string label;
    std::string documentation;
    std::vector<ParameterInfo> parameters;
    std::optional<std::size_t> activeParameter;
};

struct SignatureHelp
{
    std::vector<SignatureInfo> signatures;
    std::size_t activeSignature = 0;
    std::size_t activeParameter = 0;
};

/// SymbolKind of the protocol.
enum class SymbolKind
{
    File = 1, Module, Namespace, Package, Class, Method, Property, Field, Constructor, Enum, Interface, Function,
    Variable, Constant, String, Number, Boolean, Array, Object, Key, Null, EnumMember, Struct, Event, Operator,
    TypeParameter,
};

struct Symbol
{
    std::string name;
    std::string detail;
    SymbolKind kind = SymbolKind::Variable;
    Range range;
    Range selection;
    std::vector<Symbol> children;
};

/// Edits in several files, e.g. of a rename.
struct WorkspaceEdit
{
    std::map<std::filesystem::path, std::vector<TextEdit>> files;
};

struct SemanticToken
{
    std::size_t line = 0;
    std::size_t column = 0;
    std::size_t length = 0;
    /// Index into the legend's types; modifiers as bits of the legend's modifiers.
    std::uint32_t type = 0;
    std::uint32_t modifiers = 0;
};

struct SemanticLegend
{
    std::vector<std::string> types;
    std::vector<std::string> modifiers;
};

// ── From JSON ────────────────────────────────────────────────────────────────────────────────

/// A protocol range in `text`'s line (server units) → code points.
Range parseRange(const Json& range, std::string_view text, Encoding encoding);
/// Code points → a protocol range.
Json rangeToJson(const Range& range, std::string_view text, Encoding encoding);
Json positionToJson(Position position, std::string_view text, Encoding encoding);

std::vector<Diagnostic> parseDiagnostics(const Json& list, std::string_view text, Encoding encoding);
CompletionList parseCompletion(const Json& result, std::string_view text, Encoding encoding);
CompletionItem parseCompletionItem(const Json& item, std::string_view text, Encoding encoding);
std::optional<Hover> parseHover(const Json& result, std::string_view text, Encoding encoding);
std::optional<SignatureHelp> parseSignatureHelp(const Json& result);
std::vector<Location> parseLocations(const Json& result, const TextOf& textOf, Encoding encoding);
std::vector<Symbol> parseSymbols(const Json& result, std::string_view text, Encoding encoding);
WorkspaceEdit parseWorkspaceEdit(const Json& result, const TextOf& textOf, Encoding encoding);
std::vector<SemanticToken> parseSemanticTokens(const Json& result, std::string_view text, Encoding encoding);
/// "documentation" of the protocol: a string or MarkupContent. Plain text is fenced for Markdown.
std::string markupText(const Json& value);

} // namespace b2op::lsp
