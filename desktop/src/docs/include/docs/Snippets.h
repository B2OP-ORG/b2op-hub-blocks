#pragma once

#include "docs/Markdown.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The Python in a page as files a language server can read.
namespace b2op::docs
{

/// One code block. Many are not complete: they use the modules and names of the blocks above.
/// So a header goes in front, with their imports and simple assignments, and with what the guide
/// gives in a "::: setup" section.
struct Snippet
{
    /// The code in Document::text.
    Range range;
    /// The header and the code, with a line break at the end.
    std::string source;
    std::size_t headerLines = 0;
    /// Where each line of the header is in Document::text; nothing for those of no block.
    std::vector<std::optional<std::uint32_t>> origins;
};

/// In the order of the page. Signatures of the reference ("port.startPower(pw: int) -> None") are
/// no programs and left out.
std::vector<Snippet> pythonSnippets(const Document& document);

} // namespace b2op::docs
