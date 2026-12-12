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

} // namespace b2op::ui
