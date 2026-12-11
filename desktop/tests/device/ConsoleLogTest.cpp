#include "device/ConsoleLog.h"

#include <doctest/doctest.h>

using namespace b2op::device;

namespace
{

std::vector<std::string> texts(const ConsoleLog& log)
{
    std::vector<std::string> result;
    for (const ConsoleLine& line : log.lines())
        result.push_back(line.text);
    return result;
}

using Texts = std::vector<std::string>;

} // namespace

TEST_CASE("Text becomes lines, however it is cut")
{
    const std::string text = "one\r\ntwo\n\nÁrvíz\x1B[31m red\x1B[0m\nlast";
    for (std::size_t size = 1; size <= text.size(); ++size)
    {
        CAPTURE(size);
        ConsoleLog log;
        for (std::size_t at = 0; at < text.size(); at += size)
            log.append(ConsoleKind::Output, std::string_view(text).substr(at, size));
        REQUIRE(texts(log) == Texts{"one", "two", "", "Árvíz red", "last"});
        const std::vector<ConsoleLine::Span> spans = log.lines()[3].spans;
        REQUIRE(spans.size() == 1);
        CHECK(spans[0] == ConsoleLine::Span{7, {.colour = 2}});
        CHECK(log.lines()[4].spans.empty());
    }
}

TEST_CASE("Devices and kinds have lines of their own")
{
    ConsoleLog log;
    log.append(ConsoleKind::Output, "a1", "A");
    log.append(ConsoleKind::Output, "b1\n", "B");
    log.append(ConsoleKind::Output, " a2\n", "A"); // goes on where A was
    log.append(ConsoleKind::Output, "half", "A");
    log.append(ConsoleKind::Error, "error\n", "A");
    log.append(ConsoleKind::Output, "more", "A");
    log.note("stopped", "A");
    log.append(ConsoleKind::Output, "x", "A");
    CHECK(texts(log) == Texts{"a1 a2", "b1", "half", "error", "more", "[stopped]", "x"});
    CHECK(log.lines()[1].device == "B");
    CHECK(log.lines()[3].kind == ConsoleKind::Error);
    CHECK(log.lines()[5].kind == ConsoleKind::Info);
    for (std::size_t i = 1; i < log.lines().size(); ++i)
        CHECK(log.lines()[i].number == log.lines()[i - 1].number + 1);
}

TEST_CASE("A lone carriage return writes over the line")
{
    ConsoleLog log;
    log.append(ConsoleKind::Output, "10%\r20%\r");
    log.append(ConsoleKind::Output, "30%\rdone\n");
    CHECK(texts(log) == Texts{"done"});
}

TEST_CASE("Colours")
{
    ConsoleLog log;
    log.append(ConsoleKind::Output, "\x1B[1;92;41mA\x1B[22mB\x1B[39;49mC\x1B[38;5;196mD\x1B[48;2;1;2;3mE\x1B[mF\n");
    const std::vector<ConsoleLine::Span> spans = log.lines()[0].spans;
    REQUIRE(spans.size() == 6);
    CHECK(spans[0].style == ConsoleStyle{.colour = 11, .background = 2, .bold = true});
    CHECK(spans[1].style == ConsoleStyle{.colour = 11, .background = 2});
    CHECK(spans[2].style == ConsoleStyle{});
    CHECK(spans[3].style == ConsoleStyle{.colour = ConsoleStyle::kRgb | 0xFF0000});
    CHECK(spans[4].style ==
          ConsoleStyle{.colour = ConsoleStyle::kRgb | 0xFF0000, .background = ConsoleStyle::kRgb | 0x010203});
    CHECK(spans[5].style == ConsoleStyle{});

    // A colour goes on in the next line. Other sequences leave no trace.
    log.clear();
    log.append(ConsoleKind::Output, "\x1B[34mblue\nalso\x1B[2J\x1B(B\n");
    CHECK(texts(log) == Texts{"blue", "alsoB"});
    CHECK(log.lines()[1].spans[0] == ConsoleLine::Span{0, {.colour = 5}});
    log.append(ConsoleKind::Output, "\x1B[" + std::string(100, '1'));
    CHECK(log.lines().back().text.size() < 102);
}

TEST_CASE("The console does not grow without limit")
{
    ConsoleLog log;
    for (std::size_t i = 0; i < ConsoleLog::kMaxLines + 500; ++i)
        log.append(ConsoleKind::Output, "line\n");
    CHECK(log.lines().size() == ConsoleLog::kMaxLines);
    CHECK(log.lines().front().number == 501);

    log.clear();
    CHECK(log.lines().empty());
    log.append(ConsoleKind::Output, std::string(10 * 1024 * 1024, 'x'));
    CHECK(log.size() <= ConsoleLog::kMaxBytes);
    CHECK(log.lines().back().text.size() <= ConsoleLog::kMaxLineLength);

    // Not in the middle of a letter.
    log.clear();
    log.append(ConsoleKind::Output, "x");
    std::string accents;
    while (accents.size() < ConsoleLog::kMaxLineLength)
        accents += "é";
    log.append(ConsoleKind::Output, accents);
    CHECK(log.lines()[0].text.size() == ConsoleLog::kMaxLineLength - 1);
}

TEST_CASE("A line that was dropped is not written to")
{
    ConsoleLog log;
    log.append(ConsoleKind::Output, "open", "A");
    for (std::size_t i = 0; i < ConsoleLog::kMaxLines; ++i)
        log.append(ConsoleKind::Output, "\n", "B");
    log.append(ConsoleKind::Output, "again", "A");
    CHECK(log.lines().back().text == "again");
    log.clear();
    log.append(ConsoleKind::Output, "new", "A");
    CHECK(texts(log) == Texts{"new"});
}
