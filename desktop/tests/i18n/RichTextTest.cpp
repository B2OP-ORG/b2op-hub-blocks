#include "i18n/RichText.h"

#include <doctest/doctest.h>

using b2op::i18n::parseRichText;
using b2op::i18n::TextSpan;
using Spans = std::vector<TextSpan>;

TEST_CASE("Inline tags become spans")
{
    CHECK(parseRichText("plain") == Spans{{"plain", false, false, false}});
    CHECK(parseRichText("a <b>bold</b> z") ==
          Spans{{"a ", false, false, false}, {"bold", true, false, false}, {" z", false, false, false}});
    CHECK(parseRichText("<code>/sd/&lt;name&gt;/</code>") == Spans{{"/sd/<name>/", false, false, true}});
    CHECK(parseRichText("<strong><em>x</em></strong>") == Spans{{"x", true, true, false}});
    CHECK(parseRichText("one<br/>two") == Spans{{"one\ntwo", false, false, false}});
    CHECK(parseRichText("").empty());
}

TEST_CASE("What is not markup stays text")
{
    CHECK(parseRichText("import <name> & 1 < 2") == Spans{{"import <name> & 1 < 2", false, false, false}});
    CHECK(parseRichText("a <") == Spans{{"a <", false, false, false}});
}
