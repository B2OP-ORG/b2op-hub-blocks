#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace b2op::i18n
{

/// Piece of a text with one look.
struct TextSpan
{
    std::string text;
    bool bold = false;
    bool italic = false;
    bool code = false;

    friend bool operator==(const TextSpan&, const TextSpan&) = default;
};

/// Splits a catalog text with inline tags: <b> <strong> <i> <em> <code> <kbd> <br/>, and the
/// entities &lt; &gt; &amp; &quot; &nbsp;. <br/> becomes a line break. Other tags are text.
std::vector<TextSpan> parseRichText(std::string_view text);

} // namespace b2op::i18n
