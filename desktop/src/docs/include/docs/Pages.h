#pragma once

#include "docs/ApiModel.h"

#include <string>
#include <string_view>

// Pages as Markdown: reference pages made from the stubs, and what guides have beyond Markdown.
// Ported from src/docs/pages.ts and only.ts; gives the same text.
//
// Page ids: "guide:<id>", "api:<module>", "api:<module>#<member>". Links to them in Markdown have
// the address "doc:<page id>".
namespace b2op::docs
{

/// The anchor of a reference entry on its module's page.
std::string anchorFor(std::string_view member);
std::string modulePage(const Module& module, const Reference& reference);

/// A guide without its sections for the web app ("::: only web").
std::string withoutWebParts(std::string_view markdown);
/// A guide with its "::: api <name>" lines replaced by reference cards.
std::string expandGuide(std::string_view markdown, const Reference& reference);
/// Its first heading.
std::string titleOf(std::string_view markdown, std::string_view fallback);

} // namespace b2op::docs
