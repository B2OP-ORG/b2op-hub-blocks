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

/// The same as Markdown for docs::parseMarkdown(), which keeps to the rules.
std::string helpMarkdown(std::string_view text);
/// Help with a link to the documentation page `page` below it, unless that is empty.
std::string helpWithPage(const std::string& markdown, const std::string& page);

} // namespace b2op::ui
