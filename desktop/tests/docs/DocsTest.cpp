// The reference and the pages are the same as the web app's (tests/data/golden/docs.json), and
// what tests/docs.spec.ts checks there.

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Paths.h"
#include "docs/Library.h"
#include "docs/Markdown.h"
#include "docs/Pages.h"
#include "docs/Pictures.h"
#include "docs/Snippets.h"
#include "docs/Rst.h"
#include "docs/StubParser.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <set>
#include <thread>

using namespace b2op;
using namespace b2op::docs;
using Json = nlohmann::json; // members in any order

namespace
{

const Json& golden()
{
    static const Json json = Json::parse(base::readFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "docs.json").value());
    return json;
}

const std::filesystem::path& resources()
{
    static const std::filesystem::path path = base::locatePaths().value().resources.value();
    return path;
}

const Content& content()
{
    static const Content c = loadContent(resources(), "en").value();
    return c;
}

Json toJson(const std::vector<Member>& members)
{
    Json out = Json::array();
    for (const Member& m : members)
    {
        Json j{{"name", m.name}, {"doc", m.doc}};
        switch (m.kind)
        {
        case Member::Kind::Function:
            j.update({{"kind", "function"}, {"signature", m.signature}, {"overloads", m.overloads}, {"decorators", m.decorators}});
            break;
        case Member::Kind::Attribute:
            j["kind"] = "attribute";
            if (m.type)
                j["type"] = *m.type;
            if (m.value)
                j["value"] = *m.value;
            break;
        case Member::Kind::Class:
            j.update({{"kind", "class"}, {"bases", m.bases}, {"members", toJson(m.members)}});
            break;
        }
        out.push_back(std::move(j));
    }
    return out;
}

const Member* find(const std::vector<Member>& members, std::string_view name)
{
    for (const Member& m : members)
    {
        if (m.name == name)
            return &m;
    }
    return nullptr;
}

constexpr std::string_view kStub = R"("""Module doc.

More text.
"""
from typing import overload
from lpf2.devices import hub_led as _hub_led
from . import lcd as lcd

led: _hub_led
"""The LED."""
RED: int = 9
"""Red."""

def plain(a: int, b: str = "x") -> None:
    """Do a thing.

    Args:
        a: first
    """
    ...

def oneline(x) -> int: ...

def multi(
    a: int,
    b: int,
) -> int:
    """Multi-line signature."""
    ...

class thing(base):
    """A thing."""

    speed: int
    """Speed."""

    def __init__(self, port: int) -> None: ...

    @staticmethod
    def make(n: int) -> "thing":
        """Factory."""
        ...

    @overload
    def go(self) -> None:
        """Go."""
        ...
    @overload
    def go(self, speed: int) -> None: ...

    def _hidden(self) -> None: ...
)";

} // namespace

TEST_CASE("stubs: names, signatures and docstrings")
{
    const ParsedModule m = parseStub(kStub, "hub", true);
    CHECK(m.doc == "Module doc.\n\nMore text.");
    CHECK(m.imports.at("_hub_led") == "lpf2.devices.hub_led");
    CHECK(m.imports.at("lcd") == "hub.lcd");
    CHECK(find(m.members, "led")->type == "_hub_led");
    CHECK(find(m.members, "led")->doc == "The LED.");
    CHECK(find(m.members, "RED")->value == "9");
    CHECK(find(m.members, "plain")->signature == "(a: int, b: str = \"x\") -> None");
    CHECK(find(m.members, "plain")->doc == "Do a thing.\n\nArgs:\n    a: first");
    CHECK(find(m.members, "oneline")->signature == "(x) -> int");
    CHECK(find(m.members, "multi")->signature == "(a: int, b: int,) -> int");
    const Member* cls = find(m.members, "thing");
    REQUIRE(cls);
    CHECK(cls->bases == std::vector<std::string>{"base"});
    CHECK(cls->members.size() == 5);
    CHECK(find(cls->members, "__init__")->signature == "(port: int) -> None");
    CHECK(find(cls->members, "make")->signature == "(n: int) -> \"thing\"");
    CHECK(find(cls->members, "go")->overloads == std::vector<std::string>{"(speed: int) -> None"});
    CHECK(find(cls->members, "go")->doc == "Go.");
    // From a file with Windows line ends too.
    std::string windows;
    for (const char c : kStub)
        windows += c == '\n' ? "\r\n" : std::string(1, c);
    CHECK(toJson(parseStub(windows, "hub", true).members) == toJson(m.members));

    const auto lines = logicalLines("x: int  # comment\ny = (1,\n  2)\n");
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].text == "x: int");
    CHECK(lines[1].text == "y = (1, 2)");
    CHECK(cleanDoc("First.\n\n    Second\n      third\n") == "First.\n\nSecond\n  third");
}

TEST_CASE("the reference is the web app's")
{
    const Json& expected = golden()["modules"];
    CHECK(content().reference->modules().size() == expected.size());
    for (const auto& [name, module] : content().reference->modules())
    {
        CAPTURE(name);
        REQUIRE(expected.contains(name));
        const Json actual{{"name", module.name},       {"title", module.title},          {"doc", module.doc},
                          {"imports", module.imports}, {"members", toJson(module.members)}, {"children", module.children}};
        const Json difference = Json::diff(expected[name], actual);
        CHECK_MESSAGE(difference.empty(), difference.dump(1).substr(0, 2000));
    }
}

TEST_CASE("search entries are the web app's")
{
    std::vector<SearchHit> hits = content().reference->searchIndex();
    std::ranges::sort(hits, {}, &SearchHit::id);
    const Json& expected = golden()["search"];
    REQUIRE(hits.size() == expected.size());
    for (std::size_t i = 0; i < hits.size(); ++i)
        CHECK(Json{{"id", hits[i].id}, {"label", hits[i].label}, {"detail", hits[i].detail}} == expected[i]);
}

TEST_CASE("names lead to entries")
{
    const Reference& r = *content().reference;
    CHECK(r.resolveName("_hub_led", "hub") == Target{"lpf2.devices", "hub_led"});
    CHECK(r.resolveName("sd_remount", "hub") == Target{"hub", "sd_remount"});
    CHECK(r.resolveQualified("hub.lcd.on") == Target{"hub.lcd", "on"});
    CHECK_FALSE(r.resolveQualified("nope.nothing"));
    CHECK_FALSE(r.resolveQualified(""));
    CHECK_FALSE(r.module("lvgl"));
    CHECK(parseTarget("api:hub.lcd#on") == Target{"hub.lcd", "on"});
    CHECK(parseTarget("api:hub") == Target{"hub", ""});
    CHECK_FALSE(parseTarget("api:hub#"));
    CHECK_FALSE(parseTarget("guide:motors"));
    CHECK(summary("Turn it on. Then more.\n\nDetails.") == "Turn it on.");
}

TEST_CASE("docstrings become the web app's Markdown")
{
    const Reference& r = *content().reference;
    for (const Json& sample : golden()["rst"])
    {
        CHECK(rstToMarkdown(sample["source"].get<std::string>(), [&](std::string_view name) -> std::optional<std::string> {
                  if (name.starts_with('~'))
                      name.remove_prefix(1);
                  const std::optional<Target> t = r.resolveQualified(name);
                  return t ? std::optional("doc:" + t->module + "/" + t->member) : std::nullopt;
              }) == sample["markdown"].get<std::string>());
    }
}

TEST_CASE("reference pages are the web app's")
{
    for (const auto& [name, markdown] : golden()["pages"].items())
    {
        CAPTURE(name);
        const std::optional<Page> page = content().page("api:" + name);
        REQUIRE(page);
        CHECK(page->markdown == markdown.get<std::string>());
    }
}

TEST_CASE("every guide is the web app's, shows completely, and its links lead somewhere")
{
    for (const auto& [language, guides] : golden()["guides"].items())
    {
        const Content c = loadContent(resources(), language, content().reference).value();
        CHECK(c.guides.size() == content().guides.size());
        for (const Guide& guide : c.guides)
        {
            CAPTURE(language);
            CAPTURE(guide.id);
            const std::optional<Page> page = c.page("guide:" + guide.id);
            REQUIRE(page);
            CHECK(guide.language == (guides.contains(guide.id) ? language : "en"));
            if (guides.contains(guide.id))
                CHECK(page->markdown == guides[guide.id].get<std::string>());
            CHECK_FALSE(page->markdown.contains("Unknown reference"));
        }
    }
    std::vector<std::string> ids;
    for (const Guide& guide : content().guides)
        ids.push_back("guide:" + guide.id);
    for (const auto& [name, module] : content().reference->modules())
        ids.push_back("api:" + name);
    for (const std::string language : {"en", "hu"})
    {
        const Content c = loadContent(resources(), language, content().reference).value();
        for (const std::string& id : ids)
        {
            CAPTURE(language);
            CAPTURE(id);
            const Document document = parseMarkdown(c.page(id)->markdown);
            CHECK(document.problems == std::vector<std::string>{});
            CHECK_FALSE(document.text.contains(":::"));
            for (const std::string& link : document.links)
            {
                CAPTURE(link);
                if (!link.starts_with("doc:"))
                {
                    CHECK((link.starts_with("https://") || link.starts_with("mailto:")));
                    continue;
                }
                const std::optional<Page> target = c.page(std::string_view(link).substr(4));
                REQUIRE(target);
                // The page has the anchor. Annotations also link private types (hub.imu._vec3), as in
                // the web app; those lead to the page only.
                if (!target->anchor.empty() && !link.contains("#_"))
                    CHECK(target->markdown.contains("<a id=\"" + target->anchor + "\"></a>"));
            }
        }
    }
}

TEST_CASE("every picture of the guides is there, for both languages and looks")
{
    std::set<std::filesystem::path> found;
    const std::function<void(const std::vector<Block>&, const std::string&)> look = [&](const std::vector<Block>& blocks, const std::string& language) {
        for (const Block& block : blocks)
        {
            look(block.children, language);
            if (block.kind != Block::Kind::Picture)
                continue;
            CAPTURE(block.picture);
            if (block.picture.starts_with("blocks/"))
            {
                const std::optional<std::filesystem::path> source = findBlocksSource(pictureSources(resources()), block.picture);
                REQUIRE(source);
                found.insert(*source);
                continue;
            }
            for (const bool dark : {false, true})
            {
                const std::optional<PictureFile> file = findPicture(resources(), block.picture, language, dark);
                REQUIRE(file);
                const std::string name = file->path.filename().string();
                CHECK((block.picture.starts_with("screens/") || name.contains("." + language + ".")));
                CHECK_FALSE(name.contains(".web."));
                found.insert(file->path);
            }
        }
    };
    for (const std::string language : {"en", "hu"})
    {
        const Content c = loadContent(resources(), language, content().reference).value();
        for (const Guide& guide : c.guides)
            look(parseMarkdown(c.page("guide:" + guide.id)->markdown).blocks, language);
    }
    // What is shipped is what is shown, or what blocks on it are about.
    std::set<std::filesystem::path> shipped;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(resources() / "pictures"))
        if (entry.is_regular_file() && !entry.path().string().contains("sources/screens") && !entry.path().string().contains("sources/app"))
            shipped.insert(entry.path());
    CHECK(found == shipped);
    CHECK(found.size() > 20);

    CHECK(findPicture(resources(), "app/run", "xx", false)->path.filename() == "run.desktop.en.light.png");
    CHECK_FALSE(findPicture(resources(), "app/nothing", "en", false));
    CHECK_FALSE(findPicture(resources(), "../stubs/hub", "en", false));
    CHECK_FALSE(findPicture(resources(), "screens/../screens/menu", "en", false));
    CHECK_FALSE(findBlocksSource(pictureSources(resources()), "blocks/nothing"));
    CHECK_FALSE(findBlocksSource(pictureSources(resources()), "blocks/../blocks/motor-run"));
    CHECK_FALSE(findBlocksSource(pictureSources(resources()), "app/main"));
}

TEST_CASE("code of a page as files: with the names of the blocks above")
{
    const Document d = parseMarkdown("```python\nfrom lpf2 import color\nport = hub.ports.A\nwhile True:\n    x = 1\n```\n\n"
                                     "```text\ny = 2\n```\n\n> ```python\n> z = [\n>     1]\n> a == port\n> ```\n\n"
                                     "```python\nport.startPower(pw: int) -> None\n```\n\n```python\nport.name()\n```\n");
    const std::vector<Snippet> all = pythonSnippets(d);
    REQUIRE(all.size() == 3);
    CHECK(all[0].headerLines == 2);
    CHECK(all[0].source.ends_with(")\nfrom lpf2 import color\nport = hub.ports.A\nwhile True:\n    x = 1\n"));
    // Nothing that is indented, goes on in the next line or is no assignment.
    CHECK(all[2].headerLines == 4);
    CHECK(all[2].source.ends_with(")\nfrom lpf2 import color\nport = hub.ports.A\nport.name()\n"));
    CHECK(d.text.substr(all[2].range.begin, all[2].range.end - all[2].range.begin) == "port.name()");
    REQUIRE(all[2].origins.size() == 4);
    CHECK_FALSE(all[2].origins[0]);
    CHECK(d.text.substr(*all[2].origins[3]).starts_with("port = hub"));

    // What the guide adds is for the server only.
    const Document hidden = parseMarkdown(withoutWebParts("Text.\n\n::: setup\nclass A:\n    b = 1\n\na: A\n:::\n```python\na.b\n```\n\n```python\nc\n```\n"));
    CHECK(hidden.problems.empty());
    CHECK(hidden.text == "Text.\n\na.b\n\nc");
    const std::vector<Snippet> with = pythonSnippets(hidden);
    REQUIRE(with.size() == 2);
    CHECK(with[0].source.contains("time\nclass A:\n    b = 1\n\na: A\nmotor = "));
    CHECK(with[0].headerLines == 6);
    CHECK_FALSE(with[0].origins[5]);
    CHECK(with[1].headerLines == 2);
}

TEST_CASE("sections for one app")
{
    const char* md = "# T\n\nBoth.\n\n::: only desktop\nD\n\n::: api hub.exit\n:::\n::: only web\nW\n:::\nEnd.";
    CHECK(withoutWebParts(md) == "# T\n\nBoth.\n\nD\n\n::: api hub.exit\nEnd.");
    CHECK(withoutWebParts("no sections\n:::") == "no sections\n:::");
    CHECK(titleOf(md, "x") == "T");
    CHECK(titleOf("no title", "x") == "x");
}

TEST_CASE("the library reads in the background, and again for another language")
{
    base::MainQueue queue;
    const auto wait = [&](const Library& library, unsigned revision) {
        for (int i = 0; i < 1000 && library.revision() < revision; ++i)
        {
            queue.run();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return library.revision() == revision;
    };
    Library library(resources(), queue);
    CHECK_FALSE(library.content());
    library.want("en");
    library.want("en");
    REQUIRE(wait(library, 1));
    CHECK(library.content()->guide("motors")->title == "Motors");
    const Reference* reference = library.content()->reference.get();
    library.want("hu");
    CHECK(library.content()->language == "en");
    REQUIRE(wait(library, 2));
    CHECK(library.content()->language == "hu");
    CHECK(library.content()->guide("motors")->language == "hu");
    CHECK(library.content()->reference.get() == reference);

    test::TemporaryDirectory empty;
    Library broken(empty.path(), queue);
    broken.want("en");
    REQUIRE(wait(broken, 1));
    CHECK(broken.error());
    CHECK_FALSE(broken.content());
    // Gone before the answer.
    {
        Library gone(resources(), queue);
        gone.want("en");
    }
    queue.run();
}
