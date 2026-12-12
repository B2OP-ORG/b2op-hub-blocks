#pragma once

#include <string>
#include <string_view>

namespace b2op::ui
{

/// Inline Markdown and reST (`code`, ``code``, **bold**, *italic*, :func:`name`) as the tags of
/// richText(); everything else escaped.
std::string markdownInline(std::string_view text);

/// Draws documentation from the language server: Markdown with fenced code (coloured as Python),
/// rules, headings, lists and paragraphs; reST docstrings read well enough too. `width`: wrap
/// width in pixels.
void markdownView(std::string_view markdown, float width);

} // namespace b2op::ui
