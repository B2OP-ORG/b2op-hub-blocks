// Search in the documentation, and what context help leads to.

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Json.h"
#include "base/Paths.h"
#include "base/Strings.h"
#include "docs/Library.h"
#include "docs/Markdown.h"
#include "docs/Search.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <functional>

using namespace b2op;
using namespace b2op::docs;

namespace
{

const std::filesystem::path& resources()
{
    static const std::filesystem::path path = base::locatePaths().value().resources.value();
    return path;
}

const Content& content(std::string_view language)
{
    static const Content en = loadContent(resources(), "en").value();
    static const Content hu = loadContent(resources(), "hu", en.reference).value();
    return language == "hu" ? hu : en;
}

std::vector<std::string> pagesFor(const std::string& language, std::string_view query)
{
    std::vector<std::string> pages;
    for (const SearchResult& r : content(language).search.find(query))
        pages.push_back(r.page);
    return pages;
}

std::string firstFor(const std::string& language, std::string_view query)
{
    const std::vector<std::string> pages = pagesFor(language, query);
    return pages.empty() ? std::string() : pages.front();
}

/// The page exists and has the place that the id names.
bool leadsSomewhere(const Content& content, const std::string& id)
{
    const std::optional<Page> page = content.page(id);
    if (!page)
        return false;
    if (page->anchor.empty())
        return !id.contains('#');
    const Document document = parseMarkdown(page->markdown);
    const std::function<bool(const std::vector<Block>&)> has = [&](const std::vector<Block>& blocks) {
        return std::ranges::any_of(blocks, [&](const Block& b) { return std::ranges::contains(b.anchors, page->anchor) || has(b.children); });
    };
    return has(document.blocks);
}

} // namespace

TEST_CASE("folding: capital letters and accents")
{
    CHECK(folded("Nagyítás ÁRVÍZTŰRŐ tükörfúrógép") == "nagyitas arvizturo tukorfurogep");
    CHECK(folded("ÀÆÇÏÐÑØÜÝß÷×þ ÿ Čeština Łódź Žluť İı ſ") == "aacidnouys÷×þ y cestina lodz zlut ii s");
    CHECK(folded("程序 😀 A") == "程序 😀 a");
    std::vector<std::size_t> origins;
    CHECK(folded("áb", &origins) == "ab");
    CHECK(origins == std::vector<std::size_t>{0, 2});
}

TEST_CASE("search in English")
{
    CHECK(firstFor("en", "motors") == "guide:motors");
    CHECK(firstFor("en", "MOTORS") == "guide:motors");
    CHECK(firstFor("en", "hub.lcd.on") == "api:hub.lcd#on");
    CHECK(firstFor("en", "hub.exit()") == "api:hub#exit");
    CHECK(firstFor("en", "exit") == "api:hub#exit");
    CHECK(firstFor("en", "unplugging the expander") == "guide:port-expander#section-2");
    // Words of a text, in any order; the section comes with a piece of its text.
    const std::vector<SearchResult> found = content("en").search.find("glow slowly blink");
    CHECK(found.empty());
    const std::vector<SearchResult> usb = content("en").search.find("esp32-s3 generic");
    REQUIRE_FALSE(usb.empty());
    CHECK(std::ranges::any_of(usb, [](const SearchResult& r) { return r.isGuide && r.detail.contains("ESP32-S3"); }));
    CHECK(pagesFor("en", "").empty());
    CHECK(pagesFor("en", "  ?! ").empty());
    CHECK(pagesFor("en", "xyzzyplugh").empty());
    CHECK(content("en").search.find("a", 7).size() == 7);
}

TEST_CASE("search in Hungarian, with and without accents")
{
    CHECK(firstFor("hu", "mozgásérzékelő") == "guide:motion-sensor");
    CHECK(firstFor("hu", "mozgaserzekelo") == "guide:motion-sensor");
    CHECK(pagesFor("hu", "képernyő") == pagesFor("hu", "KEPERNYO"));
    CHECK(firstFor("hu", "hub.lcd.on") == "api:hub.lcd#on");
}

TEST_CASE("every search result leads to its place")
{
    for (const char* language : {"en", "hu"})
    {
        for (const char* query : {"a", "e", "hub", "port"})
        {
            for (const SearchResult& r : content(language).search.find(query, 40))
            {
                CAPTURE(r.page);
                CHECK(leadsSomewhere(content(language), r.page));
                CHECK_NOTHROW(base::Json(r.detail).dump()); // throws for broken UTF-8
            }
        }
        // A section's result starts at the heading it names.
        for (const Guide& guide : content(language).guides)
        {
            const Document document = parseMarkdown(content(language).page("guide:" + guide.id)->markdown);
            for (const SearchResult& r : content(language).search.find(guide.title, 1000))
            {
                if (!r.page.starts_with("guide:" + guide.id + "#"))
                    continue;
                const std::string anchor = r.page.substr(r.page.find('#') + 1);
                const auto heading = std::ranges::find_if(document.blocks, [&](const Block& b) { return std::ranges::contains(b.anchors, anchor); });
                REQUIRE(heading != document.blocks.end());
                CHECK(document.text.substr(heading->range.begin, heading->range.end - heading->range.begin) == r.label);
            }
        }
    }
}

TEST_CASE("context help: every category, block and place has a page")
{
    const base::Json toolbox = base::readJsonFile(resources() / "generated" / "blocks" / "toolbox.json").value();
    for (const char* language : {"en", "hu"})
    {
        const Content& c = content(std::string_view(language));
        for (const HelpTable::Pages* pages : {&c.help.blocks, &c.help.categories, &c.help.places})
        {
            CHECK_FALSE(pages->empty());
            for (const auto& [name, page] : *pages)
            {
                CAPTURE(name);
                CAPTURE(page);
                CHECK(leadsSomewhere(c, page));
            }
        }
        for (const base::Json& category : toolbox.at("categories"))
        {
            if (category.contains("id"))
                CHECK_FALSE(HelpTable::find(c.help.categories, category.at("id").get<std::string>()).empty());
        }
    }
    CHECK(HelpTable::find(content("en").help.blocks, "math_number").empty());
}

TEST_CASE("context help: every documented name is found from its definition")
{
    const Reference& reference = *content("en").reference;
    const std::string root = "/some/folder/extra/";
    std::size_t entries = 0;
    for (const char* file : {"hub/__init__.pyi", "hub/lcd.pyi", "hub/ports.pyi", "lpf2/__init__.pyi", "lpf2/devices/__init__.pyi", "remote.pyi"})
    {
        CAPTURE(file);
        const std::string source = base::readFile(resources() / "stubs" / file).value();
        const std::vector<std::string_view> lines = base::splitLines(source);
        for (std::size_t line = 0; line < lines.size(); ++line)
        {
            const std::size_t indent = lines[line].find_first_not_of(' ');
            const std::size_t def = lines[line].find("def ");
            if (def == std::string::npos || def != indent || lines[line].substr(def + 4).starts_with('_'))
                continue;
            CAPTURE(lines[line]);
            const std::optional<Target> target = reference.definedAt(root + file, source, line, def + 4);
            REQUIRE(target);
            REQUIRE(reference.member(*target));
            const std::string_view name = lines[line].substr(def + 4, lines[line].find('(') - def - 4);
            CHECK(reference.member(*target)->name == name);
            CHECK((indent > 0) == target->member.contains('.'));
            ++entries;
        }
        CHECK(reference.definedAt(root + file, source, 0, 0));
    }
    CHECK(entries > 60);
    CHECK_FALSE(reference.definedAt("/home/x/project/main.py", "def exit():\n", 0, 4));
    CHECK_FALSE(reference.definedAt("/typeshed/stdlib/time.pyi", "x\ndef sleep(): ...\n", 1, 4));
    CHECK_FALSE(reference.definedAt("/x/hub/lcd.pyi", "", 7, 0));
}
