#include "base/Json.h"

#include "TestSupport.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"

#include <doctest/doctest.h>

using namespace b2op::base;

TEST_CASE("Key order and formatting survive a round trip")
{
    // As written by the web app: JSON.stringify(value, null, 2).
    const std::string text = "{\n"
                             "  \"zebra\": 1,\n"
                             "  \"alma\": [\n"
                             "    true,\n"
                             "    null,\n"
                             "    -2.5\n"
                             "  ],\n"
                             "  \"name\": \"Első \\\"robot\\\"\",\n"
                             "  \"empty\": {},\n"
                             "  \"none\": [],\n"
                             "  \"m\": {\n"
                             "    \"b\": 1,\n"
                             "    \"a\": 2\n"
                             "  }\n"
                             "}\n";
    const Result<Json> value = parseJson(text);
    REQUIRE(value);
    CHECK(formatJson(*value) == text);
}

TEST_CASE("Invalid JSON is an error with a position")
{
    const Result<Json> value = parseJson("{\"a\": }");
    REQUIRE_FALSE(value);
    CHECK(value.error().key == errors::kInvalidJson);
    CHECK(value.error().detail.find("column 7") != std::string::npos);
    CHECK_FALSE(parseJson(""));
}

TEST_CASE("JSON files")
{
    const b2op::test::TemporaryDirectory directory;
    const std::filesystem::path file = directory.path() / "new folder" / "settings.json";
    const Json value = {{"b", 1}, {"a", {1, 2}}};
    REQUIRE(writeJsonFile(file, value));
    CHECK(readJsonFile(file).value() == value);

    REQUIRE(writeFile(file, "oops"));
    const Result<Json> broken = readJsonFile(file);
    REQUIRE_FALSE(broken);
    CHECK(broken.error().key == errors::kInvalidJson);
    CHECK(broken.error().detail.find("settings.json") != std::string::npos);
}
