#include "base/Strings.h"

#include "CommandLine.h"

#include <doctest/doctest.h>

using namespace b2op::base;
using Views = std::vector<std::string_view>;

TEST_CASE("trim removes whitespace at both ends")
{
    CHECK(trim("  a b\r\n") == "a b");
    CHECK(trim(" \t ").empty());
    CHECK(trim("").empty());
}

TEST_CASE("split keeps empty parts")
{
    CHECK(split("a::b", ':') == Views{"a", "", "b"});
    CHECK(split("", ':') == Views{""});
    CHECK(split("a:", ':') == Views{"a", ""});
}

TEST_CASE("splitLines accepts both line endings")
{
    CHECK(splitLines("a\r\nb\n\nc") == Views{"a", "b", "", "c"});
    CHECK(splitLines("a\n") == Views{"a"});
    CHECK(splitLines("").empty());
}

TEST_CASE("Paths survive the way to UTF-8 and back")
{
    for (const char* text : {"Dokumentumok/Első program.py", "árvíztűrő tükörfúrógép", "日本語", "🤖"})
        CHECK(pathToUtf8(pathFromUtf8(text)) == text);
}

TEST_CASE("windowsCommandLine quotes like the C runtime expects")
{
    const auto line = [](const std::vector<std::string>& arguments) { return windowsCommandLine("p", arguments); };
    CHECK(line({}) == R"("p")");
    CHECK(line({"plain", "a\\b\\"}) == R"("p" plain a\b\)");
    CHECK(line({"with space"}) == R"("p" "with space")");
    CHECK(line({""}) == R"("p" "")");
    CHECK(line({R"(C:\My Files\)"}) == R"("p" "C:\My Files\\")");
    CHECK(line({R"(say "hi")"}) == R"("p" "say \"hi\"")");
    CHECK(line({R"(\")"}) == R"("p" "\\\"")");
}
