#include "lsp/Framing.h"
#include "lsp/Text.h"

#include <doctest/doctest.h>

using namespace b2op::lsp;

TEST_CASE("columns convert to the server's units and back")
{
    // á: 2 bytes, 1 UTF-16 unit. 😀: 4 bytes, 2 UTF-16 units. 中: 3 bytes, 1 unit.
    const std::string_view line = "á😀中x";
    CHECK(toUnits(line, 0, Encoding::Utf16) == 0);
    CHECK(toUnits(line, 1, Encoding::Utf16) == 1);
    CHECK(toUnits(line, 2, Encoding::Utf16) == 3);
    CHECK(toUnits(line, 3, Encoding::Utf16) == 4);
    CHECK(toUnits(line, 4, Encoding::Utf16) == 5);
    CHECK(toUnits(line, 99, Encoding::Utf16) == 5);
    CHECK(toUnits(line, 3, Encoding::Utf8) == 9);
    CHECK(toUnits(line, 3, Encoding::Utf32) == 3);

    for (const Encoding e : {Encoding::Utf8, Encoding::Utf16, Encoding::Utf32})
    {
        for (std::size_t column = 0; column <= 4; ++column)
            CHECK(fromUnits(line, toUnits(line, column, e), e) == column);
    }
    // Inside a character: its start.
    CHECK(fromUnits(line, 2, Encoding::Utf16) == 1);
    CHECK(fromUnits(line, 4, Encoding::Utf8) == 1);
    CHECK(fromUnits(line, 999, Encoding::Utf16) == 4);
    CHECK(encodingFromName("utf-16") == Encoding::Utf16);
    CHECK(!encodingFromName("utf-7"));
}

TEST_CASE("lines and offsets")
{
    const std::string_view text = "ab\r\nő😀\n\nlast";
    CHECK(lineOf(text, 0) == "ab");
    CHECK(lineOf(text, 1) == "ő😀");
    CHECK(lineOf(text, 2).empty());
    CHECK(lineOf(text, 3) == "last");
    CHECK(lineOf(text, 4).empty());
    CHECK(offsetOf(text, {1, 1}) == 6);
    CHECK(offsetOf(text, {1, 2}) == 10);
    CHECK(offsetOf(text, {0, 9}) == 2); // stops before "\r\n"
    CHECK(offsetOf(text, {9, 0}) == text.size());
    CHECK(codePointCount("ő😀x") == 3);
}

TEST_CASE("file names become URIs and back")
{
#ifdef _WIN32
    CHECK(pathToUri(L"C:\\Users\\Árpád\\a b.py") == "file:///C:/Users/%C3%81rp%C3%A1d/a%20b.py");
    CHECK(uriToPath("file:///C:/Users/%C3%81rp%C3%A1d/a%20b.py") == std::filesystem::path(L"C:\\Users\\Árpád\\a b.py"));
    CHECK(uriToPath("file:///c%3A/x.py") == std::filesystem::path(L"c:\\x.py"));
#else
    CHECK(pathToUri("/home/árpád/a b#1.py") == "file:///home/%C3%A1rp%C3%A1d/a%20b%231.py");
    CHECK(uriToPath("file:///home/%C3%A1rp%C3%A1d/a%20b%231.py") == std::filesystem::path("/home/árpád/a b#1.py"));
    CHECK(uriToPath("file://localhost/tmp/x.py") == std::filesystem::path("/tmp/x.py"));
#endif
    CHECK(!uriToPath("untitled:1"));
    CHECK(!uriToPath("file://server/share/x.py"));
}

TEST_CASE("frames are cut out of a stream, also in small pieces and after garbage")
{
    const std::string stream = "junk\r\n\r\n" + frame(R"({"a":1})") + frame("ő") + "Content-Type: x\r\ncontent-length: 2\r\n\r\n{}";
    for (const std::size_t piece : {std::size_t(1), std::size_t(3), stream.size()})
    {
        FrameReader reader;
        std::vector<std::string> bodies;
        for (std::size_t i = 0; i < stream.size(); i += piece)
        {
            reader.feed(std::string_view(stream).substr(i, piece));
            for (std::string& body : reader.take())
                bodies.push_back(std::move(body));
        }
        CHECK(bodies == std::vector<std::string>{R"({"a":1})", "ő", "{}"});
        CHECK(reader.skipped() == 1);
    }
}
