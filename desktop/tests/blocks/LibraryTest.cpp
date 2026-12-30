// The block data the web app exports (npm run export-desktop): every type, field and text must
// be one the desktop app knows.

#include "BlocksTestSupport.h"
#include "Behaviours.h"
#include "blocks/Library.h"

#include <doctest/doctest.h>

using namespace b2op::blocks;

TEST_CASE("library: every exported type loads in every language")
{
    for (const char* language : {"en", "hu"})
    {
        CAPTURE(language);
        const auto lib = test::library(language);
        CHECK(lib->language() == language);
        CHECK(lib->types().size() > 150);
        for (const auto& [name, type] : lib->types())
        {
            CAPTURE(name);
            CHECK_FALSE((type.rows.empty() && type.fields.empty() && !type.output && !type.previous));
            CHECK(lib->theme().blockStyles.contains(type.style));
            // Types that save extra state need their behaviour here.
            if (type.hasExtraState)
                CHECK(behaviour::knowsExtraStateOf(name));
        }
    }
}

TEST_CASE("library: texts differ by language, structure does not")
{
    const auto en = test::library("en");
    const auto hu = test::library("hu");
    const BlockType* wait = en->type("hub_wait");
    REQUIRE(wait);
    CHECK(wait->rows.at(0).items.at(0).text == "wait");
    CHECK(hu->type("hub_wait")->rows.at(0).items.at(0).text == "várj");
    CHECK(wait->inputs.at("SECONDS").second == Check(std::vector<std::string>{"Number"}));
    // Hungarian has inputs English doesn't (suffixes after the index).
    CHECK(en->type("lists_getIndex")->rows.size() < hu->type("lists_getIndex")->rows.size());
    CHECK(en->message("CONTROLS_IF_MSG_ELSE") == "else");
    CHECK(hu->message("CONTROLS_IF_MSG_ELSE") == "különben");
}

TEST_CASE("library: toolbox, features and theme")
{
    const auto lib = test::library();
    const Toolbox& toolbox = lib->toolbox();
    REQUIRE_FALSE(toolbox.categories.empty());
    CHECK(toolbox.categories.front().id == "hub");
    bool variables = false;
    for (const ToolboxCategory& c : toolbox.categories)
        variables = variables || c.custom == "VARIABLE";
    CHECK(variables);
    CHECK(lib->features().blocks.at("motor_stop").all == std::vector<std::string>{"lpf2"});
    CHECK(lib->features().blocks.at("color_literal").any.size() == 1);
    CHECK(lib->theme().style("logic_blocks").primary == *parseColour("#4c97ff"));
    CHECK(parseColour("#abc") == Colour{0xaa, 0xbb, 0xcc, 0xff});
}

TEST_CASE("library: Blockly message references")
{
    const auto lib = test::library();
    CHECK(lib->resolve("%{BKY_CONTROLS_IF_MSG_ELSE}!") == "else!");
    CHECK(lib->resolve("%{BKY_NO_SUCH_KEY}") == "%{BKY_NO_SUCH_KEY}");
}
