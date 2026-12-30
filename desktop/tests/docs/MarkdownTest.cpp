#include "docs/Markdown.h"

#include <doctest/doctest.h>

using namespace b2op::docs;
using Kind = Block::Kind;

namespace
{

std::string text(const Document& d, Range range)
{
    return d.text.substr(range.begin, range.end - range.begin);
}

} // namespace

TEST_CASE("copied text is readable across blocks")
{
    const Document d = parseMarkdown("# Title\n\nSome **bold** and `code`,\nnext line.\n\n- one\n- two\n  - deeper\n\n    more\n\n"
                                     "3. three\n4. four\n\n| A | B |\n|---|--:|\n| 1 | 2 |\n\n```python\nif x:\n    y()\n```\n\n> quoted\n\n---\n\nEnd");
    CHECK(d.text == "Title\n\nSome bold and code, next line.\n\n• one\n• two\n  • deeper\n    more\n\n3. three\n4. four\n\n"
                    "A\tB\n1\t2\n\nif x:\n    y()\n\nquoted\n\nEnd");
    CHECK(d.problems.empty());
    REQUIRE(d.blocks.size() == 9);
    CHECK(d.blocks[0].kind == Kind::Heading);
    CHECK(d.blocks[0].level == 1);
    CHECK(d.blocks[2].kind == Kind::List);
    CHECK(text(d, d.blocks[2].children[1].marker) == "•");
    CHECK(d.blocks[2].children[1].children[1].kind == Kind::List);
    CHECK(text(d, d.blocks[3].children[1].marker) == "4.");
    const Block& table = d.blocks[4];
    CHECK(table.children[0].header);
    CHECK_FALSE(table.children[1].header);
    CHECK(table.children[1].children[1].align == Block::Align::Right);
    CHECK(text(d, table.children[1].children[1].range) == "2");
    CHECK(d.blocks[5].language == "python");
    CHECK(d.blocks[7].kind == Kind::Rule);
}

TEST_CASE("looks and links inside a paragraph")
{
    const Document d = parseMarkdown("a **b *c* `d`** ~~e~~ [f `g`](doc:guide:x) &amp; &#8230; https://example.com/y  \nz");
    REQUIRE(d.blocks.size() == 1);
    CHECK(d.text == "a b c d e f g & … https://example.com/y\nz");
    std::string looks;
    for (const Inline& i : d.blocks[0].inlines)
        looks += "[" + text(d, i.range) + "|" + std::to_string(i.style) + "|" + std::to_string(i.link) + "]";
    CHECK(looks == "[a |0|-1][b |1|-1][c|3|-1][ |1|-1][d|5|-1][ |0|-1][e|8|-1][ |0|-1][f |0|0][g|4|0][ & … |0|-1][https://example.com/y|0|1][\nz|0|-1]");
    CHECK(d.links == std::vector<std::string>{"doc:guide:x", "https://example.com/y"});
}

TEST_CASE("pictures stand alone and have a description")
{
    const Document d = parseMarkdown("Before.\n\n![A *red* light](picture:blocks/light)\n\nAfter.");
    CHECK(d.problems.empty());
    REQUIRE(d.blocks.size() == 3);
    CHECK(d.blocks[1].kind == Kind::Picture);
    CHECK(d.blocks[1].picture == "blocks/light");
    // The description is what is copied and searched.
    CHECK(d.text == "Before.\n\nA red light\n\nAfter.");
    CHECK(text(d, d.blocks[1].range) == "A red light");

    CHECK(parseMarkdown("![](picture:blocks/light)").problems == std::vector<std::string>{"a picture without a description"});
    CHECK(parseMarkdown("See ![light](picture:blocks/light)").problems == std::vector<std::string>{"an image"});
    CHECK(parseMarkdown("![light](picture:blocks/light) here").problems == std::vector<std::string>{"text beside a picture"});
}

TEST_CASE("the HTML that pages use, and nothing else")
{
    const Document d = parseMarkdown("<a id=\"one\"></a>\n\n### One\n\n<span class=\"doc-meta\">value = `1`</span>\n\n<div class=\"doc-card\">\n\n#### In it\n\nx\n\n</div>\n\n"
                                     "| N |\n|---|\n| <a id=\"cell\"></a>`c` |\n");
    CHECK(d.problems.empty());
    REQUIRE(d.blocks.size() == 4);
    CHECK(d.blocks[0].kind == Kind::Heading);
    CHECK(d.blocks[0].anchors == std::vector<std::string>{"one", "section-1"});
    CHECK(d.blocks[1].inlines[0].style == Inline::Meta);
    CHECK(d.blocks[1].inlines[1].style == (Inline::Meta | Inline::Code));
    CHECK(d.blocks[2].kind == Kind::Card);
    CHECK(d.blocks[2].children.size() == 2);
    CHECK(d.blocks[3].children[1].children[0].anchors == std::vector<std::string>{"cell"});

    CHECK(parseMarkdown("a <b>x</b>").problems == std::vector<std::string>{"<b>", "</b>"});
    CHECK(parseMarkdown("<div class=\"other\">\n\nx").problems.size() == 1);
    CHECK(parseMarkdown("<div class=\"doc-card\">\n\nx").problems.size() == 1);
    CHECK(parseMarkdown("</div>").problems.size() == 1);
    CHECK(parseMarkdown("![x](y.png)").problems == std::vector<std::string>{"an image"});
    CHECK(parseMarkdown("&bogus;").problems.size() == 1);
    CHECK(parseMarkdown("").blocks.empty());
}
