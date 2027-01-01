// The documentation: pages in every width, selecting and copying, links and the tabs they open.

#include "MainUiHarness.h"
#include "base/Files.h"
#include "base/Process.h"
#include "docs/BlockPicture.h"
#include "docs/DocView.h"
#include "docs/DocsUi.h"
#include "docs/Library.h"
#include "docs/Pages.h"
#include "docs/Pictures.h"
#include "docs/Snippets.h"
#include "editor/LanguageUi.h"
#include "i18n/Translations.h"
#include "lsp/Stubs.h"
#include "project/Workbench.h"
#include "projects/ProjectUi.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace b2op;
using ui::DocView;

namespace
{

/// One view that fills the window.
struct ViewHarness
{
    explicit ViewHarness(ImVec2 size = {800, 600}, float scale = 1, bool dark = true) : ui(size, scale, dark)
    {
        ui.content = [this] {
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::Begin("docs", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::PopStyleVar();
            const DocView::Events events = view.draw();
            if (!events.link.empty())
                links.push_back((events.newTab ? "new " : "") + events.link);
            if (events.openCode)
                code = *events.openCode;
            ImGui::End();
        };
    }
    /// The pictures of the guides, as in the app.
    void withPictures(std::string language = "en")
    {
        view.setBlockPictures([this, language](const std::string& name) { return blocks.find(name, language); });
        view.setPictures([language](const std::string& name, bool dark) {
            return docs::findPicture(base::locatePaths().value().resources.value(), name, language, dark);
        });
    }
    void show(const std::string& markdown, std::string_view anchor = {}, std::uint32_t position = 0)
    {
        view.show(docs::parseMarkdown(markdown), anchor, position);
        ui.frames(4);
    }
    ImVec2 at(std::string_view text) const
    {
        const std::optional<ImVec2> place = view.find(text);
        REQUIRE_MESSAGE(place, text);
        return *place;
    }
    float scrolled() const
    {
        for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        {
            if (std::string_view(w->Name).starts_with("docs/page"))
                return w->Scroll.y;
        }
        return -1;
    }

    test::UiHarness ui;
    ui::BlockPictures blocks{docs::pictureSources(base::locatePaths().value().resources.value())};
    // After it: the textures of its pictures go before ImGui does.
    DocView view;
    std::vector<std::string> links;
    std::string code;
};

docs::Content load(const char* language)
{
    return docs::loadContent(base::locatePaths().value().resources.value(), language).value();
}

const docs::Content& english()
{
    static const docs::Content content = load("en");
    return content;
}

void addModules(const docs::Reference& reference, const std::vector<std::string>& names, std::vector<std::string>& pages)
{
    for (const std::string& name : names)
    {
        pages.push_back("api:" + name);
        addModules(reference, reference.module(name)->children, pages);
    }
}

std::vector<std::string> pagesOf(const docs::Content& content)
{
    std::vector<std::string> pages;
    for (const docs::Guide& guide : content.guides)
        pages.push_back("guide:" + guide.id);
    addModules(*content.reference, content.reference->roots(), pages);
    return pages;
}

std::string paragraphs(int count)
{
    std::string text;
    for (int i = 0; i < count; ++i)
        text += "Paragraph number" + std::to_string(i) + "x with some more words, so that it needs several lines when the page is narrow.\n\n";
    return text;
}

ui::DocDocument* pageIn(test::MainUiHarness& h)
{
    return dynamic_cast<ui::DocDocument*>(h.main.editors().active());
}

void openPage(test::MainUiHarness& h, const std::string& page, bool newTab = false)
{
    REQUIRE(h.waitFor([&] { return h.main.docs().content() != nullptr; }));
    h.main.docs().open(page, newTab);
    h.ui.frames(5);
    REQUIRE(pageIn(h));
}

} // namespace

TEST_CASE("Every page of the documentation fits at every width")
{
    for (const char* language : {"en", "hu"})
    {
        const docs::Content content = load(language);
        const std::vector<std::string> pages = pagesOf(content);
        CHECK(pages.size() > 50);
        for (const ImVec2 size : {ImVec2{180, 300}, ImVec2{420, 600}, ImVec2{1400, 600}})
        {
            ViewHarness h(size);
            h.withPictures(language);
            for (const std::string& id : pages)
            {
                CAPTURE(language);
                CAPTURE(id);
                CAPTURE(size.x);
                h.show(content.page(id).value().markdown);
                CHECK(h.view.fits());
                CHECK(h.view.contentHeight() > 50);
            }
        }
    }
}

TEST_CASE("Pictures of documentation pages")
{
    struct Sample
    {
        const char* name;
        const char* page;
        ImVec2 size;
        float scale;
        bool dark;
    };
    for (const Sample& s : {Sample{"docs-guide-dark", "guide:motors", {820, 900}, 1, true},
                            Sample{"docs-guide-light", "guide:motors", {820, 900}, 1, false},
                            Sample{"docs-guide-narrow", "guide:motors", {300, 900}, 1, true},
                            Sample{"docs-table-150", "api:lpf2.device_type", {900, 700}, 1.5f, false},
                            Sample{"docs-table-narrow", "api:lpf2.device_type", {300, 700}, 1, false},
                            Sample{"docs-module-dark", "api:lpf2.devices", {820, 900}, 1, true}})
    {
        CAPTURE(s.name);
        ViewHarness h(s.size, s.scale, s.dark);
        h.withPictures();
        h.show(english().page(s.page).value().markdown);
        const std::string problem = test::checkPicture(s.name, h.ui.picture(), 3, 200);
        CHECK_MESSAGE(problem.empty(), problem);
    }
}

TEST_CASE("Pictures in a page: their size, width of the page, looks and description")
{
    const std::string page = "Before.\n\n![The editor](picture:app/run)\n\nAfter.";
    SUBCASE("wide")
    {
        ViewHarness h({1200, 900});
        h.withPictures();
        h.show(page);
        REQUIRE(h.view.pictureCount() == 1);
        const ImRect wide = h.view.pictureRect(0).value();
        // As wide as the page: its text has the size it has in the program.
        CHECK(wide.GetWidth() > 700);
        CHECK(wide.GetWidth() < 860);
        CHECK(std::abs(wide.GetWidth() / wide.GetHeight() - 820.0f / 620) < 0.01f);
        CHECK(h.at("Before.").y < wide.Min.y);
        CHECK(h.at("After.").y > wide.Max.y);
        // The middle of the picture is that of the dark one, then of the light one.
        const auto brightness = [&] {
            const test::Picture shown = h.ui.picture();
            const ImRect r = h.view.pictureRect(0).value();
            const std::uint32_t pixel = shown.at(static_cast<int>(r.GetCenter().x), static_cast<int>(r.GetCenter().y));
            return (pixel & 0xFF) + (pixel >> 8 & 0xFF) + (pixel >> 16 & 0xFF);
        };
        CHECK(brightness() < 200);
        ui::applyLook(false, 1);
        h.ui.frames(3);
        CHECK(brightness() > 500);

        // Copied as what it shows.
        h.view.selectAll();
        CHECK(h.view.selection() == "Before.\n\nThe editor\n\nAfter.");
    }
    SUBCASE("narrow, and without the file")
    {
        ViewHarness narrow({300, 600});
        narrow.withPictures();
        narrow.show(page);
        const ImRect small = narrow.view.pictureRect(0).value();
        CHECK(small.Min.x >= 0);
        CHECK(small.Max.x <= 300);
        CHECK(std::abs(small.GetWidth() / small.GetHeight() - 820.0f / 620) < 0.02f);

        // Without the file: the description, as text.
        narrow.show("![The editor](picture:app/nothing)");
        CHECK(narrow.view.pictureCount() == 0);
        CHECK(narrow.view.find("The editor"));
    }
}

TEST_CASE("Every picture of blocks is drawn from its source, in both languages")
{
    ViewHarness h({1200, 900});
    const std::filesystem::path sources = docs::pictureSources(base::locatePaths().value().resources.value());
    int count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(sources / "blocks"))
    {
        const std::string name = "blocks/" + entry.path().stem().string();
        CAPTURE(name);
        for (const char* language : {"en", "hu"})
        {
            const std::shared_ptr<ui::BlockPicture> picture = h.blocks.find(name, language);
            REQUIRE(picture);
            CHECK(picture->size().x > 100);
            CHECK(picture->size().y > 50);
            ++count;
        }
    }
    CHECK(count >= 20);
    CHECK_FALSE(h.blocks.find("blocks/nothing", "en"));
}

TEST_CASE("The page is enlarged with its blocks and pictures; reading goes on at the same place")
{
    ViewHarness h({700, 600});
    h.withPictures();
    h.show("Before.\n\n![Blocks](picture:blocks/motor-run)\n\n" + paragraphs(3) + "![The editor](picture:app/run)\n\n" + paragraphs(40));
    const ImRect blocks = h.view.pictureRect(0).value();
    const ImRect editor = h.view.pictureRect(1).value();
    const float height = h.view.contentHeight();
    h.view.setZoom(1.5f);
    h.ui.frames(4);
    CHECK(h.view.pictureRect(0)->GetWidth() == doctest::Approx(blocks.GetWidth() * 1.5f).epsilon(0.01));
    CHECK(h.view.contentHeight() > height * 1.4f);
    // Wider than the page now, so it scrolls sideways.
    CHECK(h.view.pictureRect(1)->GetWidth() == doctest::Approx(editor.GetWidth() * 1.5f).epsilon(0.01));
    CHECK(h.view.pictureRect(1)->Max.x > 700);
    CHECK(h.view.fits());
    h.view.setZoom(0.5f);
    h.ui.frames(4);
    CHECK(h.view.pictureRect(0)->GetWidth() == doctest::Approx(blocks.GetWidth() * 0.5f).epsilon(0.02));
    CHECK(h.view.fits());

    h.view.setZoom(1);
    h.ui.frames(4);
    for (int i = 0; i < 4; ++i)
        h.ui.key(ImGuiKey_PageDown);
    const std::uint32_t before = h.view.position();
    REQUIRE(before > 0);
    h.view.setZoom(2);
    h.ui.frames(4);
    CHECK(h.at(h.view.document().text.substr(before, 18)).y < 60);
}

TEST_CASE("Text is selected across blocks and copied as it reads")
{
    ViewHarness h;
    h.show("# Title\n\nSome **bold** words.\n\n- one\n- two\n\n| A | B |\n|---|---|\n| cell | other |\n\nThe end.");
    h.ui.drag({4, h.at("Title").y}, {780, h.at("The end.").y});
    CHECK(h.view.selection() == "Title\n\nSome bold words.\n\n• one\n• two\n\nA\tB\ncell\tother\n\nThe end.");
    ImGui::SetClipboardText("");
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    CHECK(std::string(ImGui::GetClipboardText()) == h.view.selection());

    // Backwards too.
    h.ui.drag({780, h.at("Some").y}, {4, h.at("Title").y});
    CHECK(h.view.selection() == "Title\n\nSome bold words.");

    h.ui.doubleClick(h.at("words"));
    CHECK(h.view.selection() == "words");
    h.ui.key(ImGuiKey_Escape);
    CHECK(h.view.selection().empty());
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    CHECK(h.view.selection() == h.view.document().text);
    h.ui.click(h.at("words"));
    CHECK(h.view.selection().empty());
}

TEST_CASE("Links: click, middle click, Ctrl, keys; selecting over one does not follow it")
{
    ViewHarness h;
    h.show("Read [the motors page](doc:guide:motors) or [another one](doc:guide:screen) now.");
    h.ui.click(h.at("motors page"));
    CHECK(h.links == std::vector<std::string>{"doc:guide:motors"});
    h.ui.click(h.at("another"), ImGuiMouseButton_Middle);
    CHECK(h.links.back() == "new doc:guide:screen");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    h.ui.click(h.at("motors page"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    h.ui.frames(2);
    CHECK(h.links.back() == "new doc:guide:motors");
    REQUIRE(h.links.size() == 3);

    h.ui.drag(h.at("motors"), h.at("page"));
    CHECK_FALSE(h.view.selection().empty());
    h.ui.click(h.at("now"));
    CHECK(h.links.size() == 3);

    h.ui.key(ImGuiKey_Tab);
    h.ui.key(ImGuiKey_Tab);
    h.ui.key(ImGuiKey_Enter);
    REQUIRE(h.links.size() == 4);
    CHECK(h.links.back() == "doc:guide:screen");
}

TEST_CASE("Reading goes on at the same place when the width changes")
{
    ViewHarness h({900, 500});
    h.show(paragraphs(60));
    CHECK(h.scrolled() == 0);
    h.ui.key(ImGuiKey_PageDown);
    h.ui.key(ImGuiKey_PageDown);
    CHECK(h.scrolled() > 500);
    const std::uint32_t before = h.view.position();
    CHECK(before > 0);
    h.ui.resize({320, 500});
    h.ui.frames(4);
    const std::string top = h.view.document().text.substr(before, 20);
    CHECK(h.at(top).y == doctest::Approx(20).epsilon(1));
    h.ui.key(ImGuiKey_End);
    CHECK(h.at("number59x").y < 500);
    h.ui.key(ImGuiKey_Home);
    CHECK(h.scrolled() == 0);

    // An anchor and a remembered place.
    h.show(paragraphs(30) + "<a id=\"there\"></a>\n\n## There\n\n" + paragraphs(30), "there");
    CHECK(h.at("There").y < 60);
    const std::uint32_t there = h.view.position();
    h.show(paragraphs(30) + "<a id=\"there\"></a>\n\n## There\n\n" + paragraphs(30), {}, there);
    CHECK(h.at("There").y < 60);
}

TEST_CASE("Long lines of code scroll sideways; code is copied and opened")
{
    ViewHarness h({400, 400});
    const std::string line = "print(" + std::string(120, 'a') + ")";
    h.show("Text\n\n```python\n" + line + "\n```\n");
    CHECK(h.view.fits());
    const float before = h.at("print").x;
    h.ui.moveMouse({200, h.at("print").y});
    ImGui::GetIO().AddMouseWheelEvent(-3, 0);
    h.ui.frames(3);
    CHECK(h.at("print").x < before - 50);

    // The buttons are in the corner while the mouse is over the code: copy, then open.
    ImGui::SetClipboardText("");
    std::vector<ImGuiID> pressed;
    for (float x = 385; x > 270; x -= 8)
    {
        const ImVec2 place{x, h.at("print").y - 4};
        h.ui.moveMouse(place);
        const ImGuiID id = ImGui::GetCurrentContext()->HoveredId;
        if (std::ranges::contains(pressed, id))
            continue;
        pressed.push_back(id);
        h.ui.click(place);
    }
    CHECK(std::string(ImGui::GetClipboardText()) == line);
    CHECK(h.code == line);
}

TEST_CASE("Addresses that may be opened")
{
    CHECK(ui::isSafeAddress("https://example.com/a?b=c"));
    CHECK(ui::isSafeAddress("HTTPS://example.com"));
    CHECK(ui::isSafeAddress("mailto:someone@example.com"));
    for (const char* address : {"http://example.com", "file:///etc/passwd", "javascript:alert(1)", "https://", "", "example.com", "/etc/passwd",
                                "https://example.com/\nfile:///x", "https://example.com/a b", " https://example.com", "ms-settings:x"})
    {
        CAPTURE(address);
        CHECK_FALSE(ui::isSafeAddress(address));
    }
}

TEST_CASE("Documentation: one tab with a history, more on request")
{
    test::MainUiHarness h;
    openPage(h, "guide:motors");
    ui::DocDocument* first = pageIn(h);
    CHECK(first->title() == "Motors");
    CHECK_FALSE(first->canStep(-1));
    h.ui.click({640, 300});
    h.ui.key(ImGuiKey_PageDown);
    h.ui.key(ImGuiKey_PageDown);
    const std::uint32_t left = first->view().position();
    CHECK(left > 0);

    openPage(h, "api:lpf2.devices#basic_motor");
    CHECK(pageIn(h) == first);
    CHECK(h.main.editors().count() == 1);
    CHECK(first->view().position() > 0);
    h.ui.key(ImGuiMod_Alt | ImGuiKey_LeftArrow);
    CHECK(first->page() == "guide:motors");
    h.ui.frames(4);
    CHECK(first->view().position() == left);
    h.ui.key(ImGuiMod_Alt | ImGuiKey_RightArrow);
    CHECK(first->page() == "api:lpf2.devices#basic_motor");
    CHECK_FALSE(first->canStep(1));

    openPage(h, "guide:screen", true);
    CHECK(h.main.editors().count() == 2);
    CHECK(pageIn(h) != first);
    // The next page goes where the reader was last.
    openPage(h, "guide:sound");
    CHECK(h.main.editors().count() == 2);
    CHECK(first->page() == "api:lpf2.devices#basic_motor");

    openPage(h, "guide:nonsense");
    CHECK(pageIn(h)->title() == i18n::tr("sidebar.tabs.docs"));
}

TEST_CASE("Documentation: one zoom for all pages, apart from that of the window")
{
    test::MainUiHarness h;
    settings::Settings& settings = h.settings.settings();
    openPage(h, "guide:motors");
    h.ui.click({640, 300});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Equal);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Equal);
    CHECK(settings.get(settings::kDocsZoom) == doctest::Approx(1.2));
    CHECK(settings.get(settings::kZoom) == 1);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Minus);
    CHECK(settings.get(settings::kDocsZoom) == doctest::Approx(1.1));

    h.ui.moveMouse({640, 300});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    h.ui.wheel(1);
    h.ui.wheel(0.5f);
    CHECK(settings.get(settings::kDocsZoom) == doctest::Approx(1.2));
    h.ui.wheel(0.5f);
    CHECK(settings.get(settings::kDocsZoom) == doctest::Approx(1.3));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    h.ui.frames(3);
    CHECK(pageIn(h)->view().position() == 0); // it did not scroll

    const float large = pageIn(h)->view().contentHeight();
    openPage(h, "guide:motors", true);
    CHECK(pageIn(h)->view().contentHeight() == large);
    h.ui.click({640, 300});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_0);
    CHECK_FALSE(settings.isSet(settings::kDocsZoom.path));
    CHECK(pageIn(h)->view().contentHeight() < large);

    // Elsewhere the same keys are for the window.
    h.main.panels().show("explorer");
    h.ui.frames(5);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Equal);
    CHECK(settings.get(settings::kZoom) == doctest::Approx(1.1));
    CHECK(settings.get(settings::kDocsZoom) == 1);
}

TEST_CASE("Python in a page: colours, help and definitions from the language server")
{
    const std::vector<std::filesystem::path> ty = base::findPrograms("ty", base::Environment::forExternalPrograms());
    if (ty.empty())
    {
        MESSAGE("ty is not installed, skipped");
        return;
    }
    const test::TemporaryDirectory cache;
    test::MainUiHarness h({1280, 800}, 1, false, [&]() -> base::Result<lsp::LanguageService::Setup> {
        base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(base::locatePaths().value().resources.value() / "stubs", cache.path());
        if (!stubs)
            return base::fail(stubs.error());
        return lsp::LanguageService::Setup{{ty.front(), {"server"}, {}}, *stubs, ""};
    });
    openPage(h, "guide:motors");
    ui::DocDocument* page = pageIn(h);
    DocView& view = page->view();
    const std::string& text = view.document().text;
    const lsp::LanguageService& service = h.main.language().service();
    REQUIRE(h.waitFor([&] { return service.status() == lsp::LanguageService::Status::Ready; }));

    // The first example of the page.
    const auto call = static_cast<std::uint32_t>(text.find("hub.ports.A.startPower(60)"));
    view.reveal({call, call});
    h.ui.frames(5);
    CHECK(h.waitFor([&] { return view.markedColour(call).has_value(); }));

    h.ui.moveMouse(view.find("startPower(60)").value());
    ImVec2 at = view.find("startPower(60)").value();
    at.x -= 20; // on the name
    h.ui.moveMouse(at);
    REQUIRE(view.hoveredName());
    CHECK(text.substr(view.hoveredName()->begin, view.hoveredName()->end - view.hoveredName()->begin) == "startPower");
    REQUIRE(h.waitFor([&] { return page->snippets().hover().has_value(); }));
    CHECK(page->snippets().hover()->text.contains("startPower"));

    // The help can be read, and leads to its page.
    const ui::HoverPopup& popup = page->snippets().popup();
    const std::string more = i18n::tr("desktop.docs.more");
    REQUIRE(h.waitFor([&] { return popup.isOpen() && popup.view().document().text.contains(more); }));
    h.ui.frames(2);
    h.ui.click(popup.view().find(more).value());
    CHECK(page->page().ends_with("#port.startPower"));
    page->step(-1);
    h.ui.frames(5);

    // A fragment without imports has help as well.
    const auto fragment = static_cast<std::uint32_t>(text.find("startSpeedForTime(2000"));
    view.reveal({fragment, fragment});
    h.ui.frames(5);
    ImVec2 there = view.find("startSpeedForTime(2000").value();
    h.ui.moveMouse({there.x - 30, there.y});
    REQUIRE(h.waitFor([&] { return page->snippets().hover() && page->snippets().hover()->text.contains("startSpeedForTime"); }));

    // F1: its page, in the same tab.
    h.ui.key(ImGuiKey_F1);
    CHECK(h.waitFor([&] { return page->page() != "guide:motors"; }));
    CHECK(page->page().ends_with("#port.startSpeedForTime"));
    CHECK(h.main.editors().count() == 1);
    page->step(-1);
    h.ui.frames(5);

    // Nothing of it counts as a problem of the user's.
    CHECK(service.diagnostics().empty());

    // Ctrl and a click: the stub.
    view.reveal({call, call});
    h.ui.frames(5);
    at = view.find("startPower(60)").value();
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    h.ui.click({at.x - 20, at.y});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    CHECK(h.waitFor([&] { return h.main.editors().count() == 2; }));
    CHECK(h.main.editors().active()->id().starts_with("stub:"));

    // A name of the page itself: the place in the page.
    h.main.editors().activate(page->id());
    h.ui.frames(5);
    const auto use = static_cast<std::uint32_t>(text.find("m.gotoAbsPosition"));
    view.reveal({use, use});
    h.ui.frames(5);
    h.ui.moveMouse({-10, -10});
    h.ui.key(ImGuiKey_F12);
    CHECK(h.waitFor([&] { return view.selection() == "m"; }));
}

TEST_CASE("The language server understands every example in the guides")
{
    const std::vector<std::filesystem::path> ty = base::findPrograms("ty", base::Environment::forExternalPrograms());
    if (ty.empty())
    {
        MESSAGE("ty is not installed, skipped");
        return;
    }
    const test::TemporaryDirectory cache;
    const std::filesystem::path resources = base::locatePaths().value().resources.value();
    test::MainUiHarness h({1280, 800}, 1, false, [&]() -> base::Result<lsp::LanguageService::Setup> {
        base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(resources / "stubs", cache.path());
        if (!stubs)
            return base::fail(stubs.error());
        return lsp::LanguageService::Setup{{ty.front(), {"server"}, {}}, *stubs, ""};
    });
    // A line that is wrong for certain, to know when the server is done.
    const std::string wrong = "not_defined_anywhere";
    struct Checked
    {
        std::string name;
        std::string source;
        std::size_t headerLines;
    };
    std::map<std::filesystem::path, Checked> files;
    ui::LanguageUi& language = h.main.language();
    for (const std::string id : {"en", "hu"})
    {
        const docs::Content content = docs::loadContent(resources, id).value();
        for (const docs::Guide& guide : content.guides)
        {
            const docs::Document document = docs::parseMarkdown(docs::expandGuide(guide.markdown, *content.reference));
            for (const docs::Snippet& snippet : docs::pythonSnippets(document))
            {
                const std::filesystem::path example = language.addSnippet(snippet.source);
                REQUIRE_FALSE(example.empty());
                // A file of the user's, which has diagnostics.
                const std::filesystem::path file = example.parent_path() / ("check_" + std::to_string(files.size()) + ".py");
                const std::string source = wrong + "\n" + snippet.source;
                REQUIRE(base::writeFile(file, source));
                files[file] = {id + "/" + guide.id, source, snippet.headerLines + 1};
            }
        }
    }
    CHECK(files.size() > 100);
    lsp::LanguageService& service = language.service();
    REQUIRE(h.waitFor([&] { return service.status() == lsp::LanguageService::Status::Ready; }));
    for (const auto& [file, checked] : files)
        service.setFile(file, checked.source, true);
    for (const auto& [file, checked] : files)
    {
        CAPTURE(file);
        REQUIRE(h.waitFor([&] {
            const auto found = service.diagnostics().find(file);
            return found != service.diagnostics().end() &&
                   std::ranges::any_of(found->second, [&](const lsp::Diagnostic& d) { return d.message.contains(wrong); });
        }));
        for (const lsp::Diagnostic& d : service.diagnostics().at(file))
        {
            // Names without a meaning have the wrong colours. Something that may be None has one.
            const bool isKnown = d.message.contains(wrong) || d.message.contains("is not defined on `None` in");
            const bool counts = d.range.start.line >= checked.headerLines &&
                                (d.code.starts_with("unresolved") || d.code.contains("missing-") || d.code == "invalid-syntax");
            // A declaration that came too late for the name.
            if (!isKnown && (counts || d.code == "invalid-declaration"))
                FAIL_CHECK(checked.name, " line ", d.range.start.line - checked.headerLines, ": ", d.message, "\n", checked.source);
        }
    }
}

TEST_CASE("Without a language server pages say nothing about it")
{
    test::MainUiHarness h;
    openPage(h, "guide:motors");
    const lsp::LanguageService& service = h.main.language().service();
    REQUIRE(h.waitFor([&] { return service.status() == lsp::LanguageService::Status::Missing; }));
    CHECK(h.main.notices().empty());
    h.main.language().ensureStarted();
    CHECK_FALSE(h.main.notices().empty());
}

TEST_CASE("Documentation follows the language")
{
    test::MainUiHarness h;
    openPage(h, "guide:motors");
    h.settings.settings().set(settings::kLanguage, "hu");
    REQUIRE(h.waitFor([&] { return h.main.docs().content()->language == "hu"; }));
    CHECK(pageIn(h)->title() == load("hu").page("guide:motors")->title);
    CHECK(pageIn(h)->title() != "Motors");
    h.settings.settings().set(settings::kLanguage, "auto");
    REQUIRE(h.waitFor([&] { return h.main.docs().content()->language == "en"; }));
    CHECK(pageIn(h)->title() == "Motors");
}

TEST_CASE("Addresses outside are shown before they are opened")
{
    test::MainUiHarness h;
    std::vector<std::string> opened;
    h.main.docs().setOpenUrl([&](const std::string& url) { opened.push_back(url); });

    CHECK_FALSE(h.main.docs().openOutside("doc:guide:motors"));
    CHECK(h.main.docs().openOutside("https://example.com/<b>"));
    h.ui.frames(3);
    CHECK(h.main.dialogs().isOpen());
    CHECK(opened.empty());
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK(opened.empty());

    h.main.docs().openOutside("https://example.com/<b>");
    h.ui.frames(3);
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK(opened == std::vector<std::string>{"https://example.com/<b>"});

    h.main.docs().openOutside("file:///etc/passwd");
    h.ui.frames(3);
    CHECK(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK(opened.size() == 1);
}

TEST_CASE("Code of a page opens as a file, with and without a project")
{
    test::MainUiHarness h;
    h.main.docs().openCode("print(1)");
    h.ui.frames(3);
    const auto* loose = dynamic_cast<const ui::TextDocument*>(h.main.editors().active());
    REQUIRE(loose);
    CHECK(loose->text() == "print(1)\n");

    project::Workbench& bench = h.main.workbench();
    const std::filesystem::path folder = bench.createProject(bench.defaultWorkspace(), "Robot", project::FileMode::Python).value();
    int id = 0;
    h.main.projects().openFolder(folder, [&](int opened) { id = opened; });
    REQUIRE(h.waitFor([&] { return id != 0; }));
    h.main.docs().openCode("print(2)");
    h.ui.frames(3);
    h.waitFor([&] { return bench.unsaved().empty(); });
    CHECK(base::readFile(folder / "example.py").value_or("<missing>") == "print(2)\n");
}

TEST_CASE("A layout saved before the documentation panel existed gets it in the primary sidebar")
{
    std::string saved;
    {
        test::MainUiHarness h;
        saved = h.main.layout().save();
    }
    // Without the container of the panel, as an older version wrote it.
    const std::size_t begin = saved.find("; shell ") + 8;
    const std::size_t end = saved.find('\n', begin);
    base::Json shell = base::Json::parse(saved.substr(begin, end - begin));
    base::Json& containers = shell["areas"]["primary"]["containers"];
    const auto before = containers.size();
    containers.erase(std::remove_if(containers.begin(), containers.end(),
                                    [](const base::Json& c) { return c["id"] == "docs"; }),
                     containers.end());
    REQUIRE(containers.size() + 1 == before);
    saved.replace(begin, end - begin, shell.dump());

    test::MainUiHarness h;
    REQUIRE(h.main.layout().load(saved));
    const auto place = h.main.panels().model().findContainer("docs");
    REQUIRE(place);
    CHECK(place->first == ui::ShellArea::Primary);
    CHECK(h.main.panels().isOpen("docs"));
    h.main.panels().show("docs");
    h.ui.frames(5);
    const ImGuiWindow* docs = ImGui::FindWindowByID(ImHashStr("###panel:docs"));
    REQUIRE(docs);
    CHECK(docs->Active);
    CHECK(docs->Pos.x < 100);
}
