#include "python/Tokenizer.h"

#include <doctest/doctest.h>

#include <random>
#include <string>
#include <vector>

using namespace b2op::python;

namespace
{

/// "text:token" for every run, e.g. "def:keyword f:functionName".
std::string show(std::string_view code)
{
    const std::u32string points = toCodePoints(code);
    std::string out;
    for (const Span& span : tokenize(code))
    {
        if (!out.empty())
            out += ' ';
        // Back to UTF-8 is not needed for the ASCII tests; others compare tokens directly.
        for (std::uint32_t i = 0; i < span.length; ++i)
        {
            const char32_t c = points[span.start + i]; // single-line tests only
            out += c < 0x80 ? static_cast<char>(c) : '?';
        }
        out += ':';
        out += tokenName(span.token);
    }
    return out;
}

/// Tokens and end states of every line, coloured one line after the other.
struct Colours
{
    std::vector<std::vector<Token>> tokens;
    std::vector<LineState> states;
    bool operator==(const Colours&) const = default;
};

Colours colourAll(const std::vector<std::u32string>& lines)
{
    Colours c;
    LineState state = 0;
    for (const std::u32string& line : lines)
    {
        std::vector<Token> tokens(line.size());
        state = tokenizeLine(line, state, tokens);
        c.tokens.push_back(std::move(tokens));
        c.states.push_back(state);
    }
    return c;
}

} // namespace

TEST_CASE("keywords, names and calls")
{
    CHECK(show("def f(x):") == "def:keyword f:functionName (:bracket x:identifier ):bracket ::punctuation");
    CHECK(show("class Motor(Base):") ==
          "class:keyword Motor:className (:bracket Base:identifier ):bracket ::punctuation");
    CHECK(show("if a and not b: return None") ==
          "if:control a:identifier and:wordOperator not:wordOperator b:identifier ::punctuation return:control "
          "None:constant");
    CHECK(show("import hub, time") == "import:control hub:identifier ,:punctuation time:identifier");
    CHECK(show("print(len(x))") ==
          "print:builtinFunction (:bracket len:builtinFunction (:bracket x:identifier )):bracket");
    CHECK(show("hub.lcd.backlight(3)") ==
          "hub:identifier .:punctuation lcd:identifier .:punctuation backlight:functionName (:bracket 3:number "
          "):bracket");
    CHECK(show("self.list = list()") ==
          "self:self .:punctuation list:identifier =:operator list:builtinType ():bracket");
    CHECK(show("x -> y := 2") == "x:identifier ->:operator y:identifier :=:operator 2:number");
}

TEST_CASE("decorators only start a line")
{
    CHECK(show("@hub.buttons.on(\"center\")") ==
          "@hub.buttons.on:decorator (:bracket \"center\":string ):bracket");
    CHECK(show("a @ b") == "a:identifier @:operator b:identifier");
}

TEST_CASE("soft keywords match and case")
{
    CHECK(show("match command:") == "match:control command:identifier ::punctuation");
    CHECK(show("    case 1:  # one") == "case:control 1:number ::punctuation # one:comment");
    CHECK(show("match = 3") == "match:identifier =:operator 3:number");
}

TEST_CASE("numbers")
{
    CHECK(show("0x1F 0b10 0o7 1_000 3.5 .5 1e-3 2j 7.") ==
          "0x1F:number 0b10:number 0o7:number 1_000:number 3.5:number .5:number 1e-3:number 2j:number 7.:number");
}

TEST_CASE("strings, prefixes and escapes")
{
    CHECK(show(R"(s = "a\nb")") == R"(s:identifier =:operator "a:string \n:escape b":string)");
    CHECK(show(R"(r"a\nb")") == R"(r:keyword "a\nb":string)");
    CHECK(show(R"(b'\x00')") == R"(b:keyword ':string \x00:escape ':string)");
    CHECK(show("'it''s'") == "'it''s':string");
    CHECK(show("x = 'open") == "x:identifier =:operator 'open:string");
    CHECK(show("# a 'quote' here") == "# a 'quote' here:comment");
    CHECK(show("x = 1  # done") == "x:identifier =:operator 1:number # done:comment");
}

TEST_CASE("f-strings have expressions inside")
{
    CHECK(show(R"(f"v={x + 1:>4}!")") ==
          R"(f:keyword "v=:string {:formatBrace x:identifier +:operator 1:number ::formatBrace >4:string }:formatBrace !":string)");
    CHECK(show(R"(f"{{lit}} {n!r}")") ==
          R"(f:keyword ":string {{:escape lit:string }}:escape  :string {:formatBrace n:identifier !r:operator }:formatBrace ":string)");
    CHECK(show(R"(f"{d['k']}")") ==
          R"(f:keyword ":string {:formatBrace d:identifier [:bracket 'k':string ]:bracket }:formatBrace ":string)");
}

TEST_CASE("triple-quoted strings go on over lines")
{
    const std::vector<std::u32string> lines{U"x = \"\"\"one", U"two # no comment", U"end\"\"\" + y", U"z"};
    const Colours c = colourAll(lines);
    CHECK(c.states[0] != 0);
    CHECK(c.states[1] == c.states[0]);
    CHECK(c.states[2] == 0);
    CHECK(c.tokens[1][4] == Token::String);
    CHECK(c.tokens[2][0] == Token::String);
    CHECK(c.tokens[2][7] == Token::Operator);
    CHECK(c.tokens[2][9] == Token::Identifier);

    // The kinds of string are told apart: a ''' string is not ended by """.
    const Colours single = colourAll({U"r'''a\\", U"\"\"\" still", U"'''"});
    CHECK(single.states[0] != 0);
    CHECK(single.states[1] == single.states[0]);
    CHECK(single.states[2] == 0);

    const Colours format = colourAll({U"f\"\"\"{a}", U"{b} \\n", U"\"\"\""});
    CHECK(format.tokens[1][1] == Token::Identifier);
    CHECK(format.tokens[1][4] == Token::Escape);
    CHECK(format.states[2] == 0);
}

TEST_CASE("non-ASCII text counts code points")
{
    const std::u32string line = toCodePoints("név = \"árvíztűrő 😀\"  # ő");
    std::vector<Token> tokens(line.size());
    CHECK(tokenizeLine(line, 0, tokens) == 0);
    CHECK(tokens[0] == Token::Identifier);
    CHECK(tokens[2] == Token::Identifier);
    CHECK(tokens[4] == Token::Operator);
    // The emoji is one code point: the closing quote comes right after it.
    const std::size_t quote = line.find(U'"', 7);
    CHECK(line[quote - 1] == U'😀');
    CHECK(tokens[quote] == Token::String);
    CHECK(tokens.back() == Token::Comment);
    CHECK(toCodePoints("a\xFF" "b") == U"a�b");
}

TEST_CASE("colouring changed lines again gives what a full pass gives")
{
    // Random edits; after each, lines are coloured again from the first changed one until the
    // state at a line's end is what it was before, like an editor does.
    const std::u32string pieces[] = {U"\"\"\"", U"'''", U"x = 1", U"f\"{a}\"", U"# c", U"def f():", U"'", U"\"",
                                     U"\\", U"{", U"}", U" ", U"r", U"b'''", U"print(x)"};
    std::mt19937 random(12345);
    std::vector<std::u32string> lines(30);
    Colours colours = colourAll(lines);
    for (int round = 0; round < 2000; ++round)
    {
        const std::size_t line = random() % lines.size();
        std::u32string& text = lines[line];
        const std::u32string& piece = pieces[random() % std::size(pieces)];
        if (random() % 4 == 0 && !text.empty())
            text.erase(random() % text.size(), 1 + random() % 3);
        else
            text.insert(text.empty() ? 0 : random() % (text.size() + 1), piece);

        for (std::size_t i = line; i < lines.size(); ++i)
        {
            const LineState start = i == 0 ? 0 : colours.states[i - 1];
            std::vector<Token> tokens(lines[i].size());
            const LineState end = tokenizeLine(lines[i], start, tokens);
            colours.tokens[i] = std::move(tokens);
            const bool same = colours.states[i] == end;
            colours.states[i] = end;
            if (same)
                break;
        }
        REQUIRE(colours == colourAll(lines));
    }
}
