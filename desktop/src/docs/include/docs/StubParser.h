#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the reference needs from a .pyi file: names, signatures, docstrings. A scan of lines, not
// a Python parser: stubs have one statement per line. Ported from src/docs/stubParser.ts.
namespace b2op::docs
{

struct Member
{
    enum class Kind
    {
        Function,
        Attribute,
        Class,
    };
    Kind kind = Kind::Function;
    std::string name;
    std::string doc;

    // Functions.
    /// Parameters with parentheses, and " -> T" when annotated.
    std::string signature;
    /// Further signatures, from @overload.
    std::vector<std::string> overloads;
    std::vector<std::string> decorators;

    // Attributes.
    std::optional<std::string> type;
    std::optional<std::string> value;

    // Classes.
    std::vector<std::string> bases;
    std::vector<Member> members;
};

struct ParsedModule
{
    std::string doc;
    std::vector<Member> members;
    /// Local name → full name, from "from X import Y as Z".
    std::map<std::string, std::string, std::less<>> imports;
};

/// `moduleName` is what relative imports start from.
ParsedModule parseStub(std::string_view source, std::string_view moduleName, bool isPackage);

// ── For tests ────────────────────────────────────────────────────────────────────────────

struct LogicalLine
{
    std::size_t indent = 0;
    std::string text;
};
/// Statements in one line each: brackets and triple-quoted strings joined, comments gone.
std::vector<LogicalLine> logicalLines(std::string_view source);
/// Python's inspect.cleandoc().
std::string cleanDoc(std::string_view doc);

} // namespace b2op::docs
