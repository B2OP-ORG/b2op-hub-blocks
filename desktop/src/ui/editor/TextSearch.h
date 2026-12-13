#pragma once

#include "base/Result.h"
#include "lsp/Text.h"

#include <string>
#include <string_view>
#include <vector>

namespace b2op::ui
{

/// What to look for in a text: plain or a regular expression (ECMAScript), per line.
struct SearchQuery
{
    std::string text;
    bool matchCase = false;
    bool wholeWord = false;
    bool regex = false;
    /// Replacements take the case of the text they replace: "foo" → "bar", "Foo" → "Bar",
    /// "FOO" → "BAR".
    bool preserveCase = false;
    bool operator==(const SearchQuery&) const = default;
};

struct SearchMatch
{
    lsp::Range range;
    /// What replaces it: the replacement with $1, $& … filled in for regular expressions.
    std::string replacement;
};

/// Every match, line by line; at most `limit`. An invalid regular expression is an error.
/// Matches never span lines; empty matches are skipped.
base::Result<std::vector<SearchMatch>> findMatches(std::string_view text, const SearchQuery& query,
                                                   std::string_view replacement = {}, std::size_t limit = 10000);

/// The text with every match replaced.
std::string replaceMatches(std::string_view text, const std::vector<SearchMatch>& matches);

/// `replacement` in the case of `matched`, as SearchQuery::preserveCase describes.
std::string withCaseOf(std::string replacement, std::string_view matched);

/// Whether a path ("lib/motor.py", '/' between folders) matches one of the comma-separated glob
/// patterns, as in the "files to include" field of VS Code: `*` and `?` within a name, `**` for
/// any number of folders, `{a,b}` and `[a-z]`. A pattern matches in any folder unless it starts
/// with "./", and a folder's name matches everything in it. Letters match in either case.
bool matchesGlobs(std::string_view path, std::string_view patterns);

} // namespace b2op::ui
