// LanguageService against the real ty, when it is installed: the acceptance test of the
// language server, in C++ (desktop/tools/lsp-acceptance/acceptance.py is the script version).

#include "lsp/LanguageService.h"

#include "base/Files.h"
#include "base/Process.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "TestSupport.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <thread>

using namespace b2op;
using namespace b2op::lsp;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{

const fs::path kStubs = fs::path(B2OP_SOURCE_DIR) / ".." / ".." / "src" / "lsp" / "stubs" / "files";

LanguageService* g_service = nullptr;

template <class F>
bool runUntil(base::MainQueue& queue, F done, std::chrono::milliseconds timeout = 20s)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!done())
    {
        if (std::chrono::steady_clock::now() > end)
            return false;
        if (g_service)
            g_service->tick();
        if (queue.run() == 0)
            std::this_thread::sleep_for(2ms);
    }
    return true;
}

std::optional<fs::path> findTy()
{
    const std::vector<fs::path> found = base::findPrograms("ty", base::Environment::forExternalPrograms());
    if (found.empty())
        return std::nullopt;
    return found.front();
}

constexpr std::string_view kMain = R"(import hub
import time
import lvgl as lv
from lpf2 import devices
from helper import helper_fn

motor = hub.ports.A.device(devices.encoder_motor)
hub.lcd.backlight(10)
time.sleep_ms(10)
helper_fn()
)";

constexpr std::string_view kHelper = "def helper_fn() -> int:\n    \"\"\"Helps.\"\"\"\n    return 1\n";

Position endOf(std::string_view text)
{
    const std::size_t line = static_cast<std::size_t>(std::ranges::count(text, '\n'));
    return {line, codePointCount(lineOf(text, line))};
}

std::vector<std::string> labels(const CompletionList& list)
{
    std::vector<std::string> result;
    for (const CompletionItem& item : list.items)
        result.push_back(item.label);
    return result;
}

bool has(const std::vector<std::string>& list, std::string_view name)
{
    return std::ranges::find(list, name) != list.end();
}

struct Fixture
{
    test::TemporaryDirectory dir;
    base::MainQueue queue;
    fs::path project = dir.path() / "projekt ő";
    std::unique_ptr<LanguageService> service;

    explicit Fixture(fs::path ty)
    {
        fs::create_directories(project);
        REQUIRE(base::writeFile(project / "main.py", kMain));
        REQUIRE(base::writeFile(project / "helper.py", kHelper));
        service = std::make_unique<LanguageService>(LanguageService::Needs{
            .queue = queue,
            .setup =
                [ty, cache = dir.path() / "cache"]() -> base::Result<LanguageService::Setup> {
                    base::Result<StubLayout> stubs = prepareStubs(kStubs, cache);
                    if (!stubs)
                        return base::fail(stubs.error());
                    return LanguageService::Setup{{ty, {"server"}, {}}, *stubs, ""};
                },
            .cache = dir.path() / "cache",
            .restart = {},
            .onChange = {},
        });
        g_service = service.get();
        service->setFolders({project});
        service->setFile(project / "main.py", kMain, true);
        service->setFile(project / "helper.py", kHelper, true);
        service->start();
        REQUIRE(runUntil(queue, [&] { return service->status() == LanguageService::Status::Ready; }));
    }

    ~Fixture() { g_service = nullptr; }

    CompletionList completeAfter(std::string_view typed)
    {
        const std::string text = std::string(kMain) + std::string(typed);
        service->setFile(project / "main.py", text, true);
        std::optional<CompletionList> list;
        REQUIRE(service->complete(project / "main.py", endOf(text), [&](CompletionList l) { list = std::move(l); }, ".") != 0);
        REQUIRE(runUntil(queue, [&] { return list.has_value(); }));
        return *list;
    }
};

} // namespace

TEST_CASE("the stubs are laid out for ty")
{
    test::TemporaryDirectory dir;
    const base::Result<StubLayout> layout = prepareStubs(kStubs, dir.path());
    REQUIRE(layout);
    CHECK(fs::exists(layout->typeshed / "stdlib" / "time.pyi"));
    CHECK(fs::exists(layout->typeshed / "stdlib" / "builtins.pyi"));
    CHECK(fs::exists(layout->extra / "hub" / "__init__.pyi"));
    CHECK(!fs::exists(layout->extra / "typings"));
    const std::string versions = base::readFile(layout->typeshed / "stdlib" / "VERSIONS").value();
    CHECK(versions.find("\nmicropython: 3.0-\n") != std::string::npos);
    CHECK(fs::is_directory(layout->environment / "lib" / "python3.10" / "site-packages"));
    // Prepared once; the second call reuses it.
    const base::Result<StubLayout> again = prepareStubs(kStubs, dir.path());
    REQUIRE(again);
    CHECK(again->typeshed == layout->typeshed);

    const Json config = tyConfiguration(*layout, dir.path() / "overlay");
    CHECK(config["environment"]["extra-paths"].size() == 2);
    CHECK(config["environment"]["python-version"] == "3.10");
}

TEST_CASE("the remote stub gets the project's controls")
{
    CHECK(isRemoteAttributeName("speed"));
    CHECK(!isRemoteAttributeName("_x"));
    CHECK(!isRemoteAttributeName("send"));
    CHECK(!isRemoteAttributeName("class"));
    CHECK(!isRemoteAttributeName("1a"));
    const std::string text = remoteStubText("def get(name: str) -> Any: ...\n\n",
                                            {{"speed", "int", "Slider", 1, "remote.json"},
                                             {"speed", "int", "Slider", 2, "other.json"},
                                             {"light", "bool", "Switch", 3, "a \"b\".json"},
                                             {"send", "int", "Button", 4, "x"}});
    CHECK(text.starts_with("def get(name: str) -> Any: ...\n\n# --- controls"));
    CHECK(text.find("\nspeed: int\n\"\"\"Slider ``speed`` (id 1) in remote.json.\"\"\"\n") != std::string::npos);
    CHECK(text.find("(id 2)") == std::string::npos);
    CHECK(text.find("in a 'b'.json") != std::string::npos);
    CHECK(text.find("send:") == std::string::npos);
    CHECK(remoteStubText("base\n", {}) == "base\n");
}

TEST_CASE("a project's remote.pyi is written beside the stubs, and goes with its last control")
{
    test::TemporaryDirectory dir;
    base::MainQueue queue;
    LanguageService service(LanguageService::Needs{
        .queue = queue,
        .setup = []() -> base::Result<LanguageService::Setup> { return base::fail("desktop.errors.toolNotFound", "test"); },
        .cache = dir.path() / "cache",
        .restart = {},
        .onChange = {},
    });
    const fs::path project = dir.path() / "robot";
    const fs::path file = dir.path() / "cache" / "remote" / base::sha256Hex(base::pathToUtf8(project.lexically_normal())).substr(0, 16) / "remote.pyi";
    service.setRemoteControls(project, "def get(name: str) -> Any: ...\n", {{"speed", "int", "Slider", 0, "controller.remote"}});
    CHECK(base::readFile(file).value_or("") == remoteStubText("def get(name: str) -> Any: ...\n", {{"speed", "int", "Slider", 0, "controller.remote"}}));
    service.setRemoteControls(project, "def get(name: str) -> Any: ...\n", {});
    CHECK_FALSE(fs::exists(file));
}

TEST_CASE("ty: completion, hover, help, navigation and diagnostics" * doctest::timeout(120))
{
    const std::optional<fs::path> ty = findTy();
    if (!ty)
    {
        MESSAGE("ty is not installed: skipped");
        return;
    }
    Fixture f(*ty);
    LanguageService& s = *f.service;
    const fs::path main = f.project / "main.py";

    SUBCASE("completion knows the hub, LVGL, MicroPython and typed handles")
    {
        CHECK(has(labels(f.completeAfter("hub.")), "ports"));
        CHECK(has(labels(f.completeAfter("hub.ports.A.")), "device"));
        CHECK(has(labels(f.completeAfter("lv.")), "screen_active"));
        CHECK(has(labels(f.completeAfter("time.")), "sleep_ms"));
        CHECK(has(labels(f.completeAfter("motor.")), "startPower"));
    }
    SUBCASE("hover, signature help, definition")
    {
        std::optional<std::optional<Hover>> hover;
        REQUIRE(s.hover(main, {7, 12}, [&](std::optional<Hover> h) { hover = std::move(h); }) != 0);
        REQUIRE(runUntil(f.queue, [&] { return hover.has_value(); }));
        REQUIRE(hover->has_value());
        CHECK((*hover)->text.find("duty") != std::string::npos);

        const std::string text = std::string(kMain) + "hub.buttons.on(\"center\", ";
        s.setFile(main, text, true);
        std::optional<std::optional<SignatureHelp>> help;
        REQUIRE(s.signatureHelp(main, endOf(text), [&](std::optional<SignatureHelp> h) { help = std::move(h); }) != 0);
        REQUIRE(runUntil(f.queue, [&] { return help.has_value(); }));
        REQUIRE(help->has_value());
        CHECK((*help)->signatures.size() >= 2);
        s.setFile(main, kMain, true);

        std::optional<std::vector<Location>> where;
        REQUIRE(s.definition(main, {8, 7}, [&](std::vector<Location> l) { where = std::move(l); }) != 0);
        REQUIRE(runUntil(f.queue, [&] { return where.has_value(); }));
        REQUIRE(!where->empty());
        CHECK(where->front().file.filename() == "time.pyi");
        CHECK(where->front().range.start.line > 0);

        where.reset();
        REQUIRE(s.definition(main, {9, 2}, [&](std::vector<Location> l) { where = std::move(l); }) != 0);
        REQUIRE(runUntil(f.queue, [&] { return where.has_value(); }));
        REQUIRE(!where->empty());
        CHECK(where->front().file == (f.project / "helper.py").lexically_normal());
        CHECK(where->front().range.start == Position{0, 4});
    }
    SUBCASE("diagnostics follow the text, also of other files")
    {
        REQUIRE(runUntil(f.queue, [&] { return s.diagnosticsRevision() > 1; }));
        runUntil(f.queue, [] { return false; }, 500ms);
        CHECK(s.diagnostics().empty());

        s.setFile(main, std::string(kMain) + "hub.no_such_thing()\n", true);
        REQUIRE(runUntil(f.queue, [&] { return s.diagnostics().contains(main.lexically_normal()); }));
        const Diagnostic& d = s.diagnostics().at(main.lexically_normal()).front();
        CHECK(d.range.start.line == 10);
        CHECK(d.range.end.column > 4);
        CHECK(d.severity == Severity::Error);

        // An unsaved change in helper.py: main.py's import of a new function works at once.
        s.setFile(main, std::string(kMain) + "from helper import fresh\n", true);
        REQUIRE(runUntil(f.queue, [&] { return s.diagnostics().contains(main.lexically_normal()); }));
        s.setFile(f.project / "helper.py", std::string(kHelper) + "def fresh(): ...\n", true);
        REQUIRE(runUntil(f.queue, [&] { return !s.diagnostics().contains(main.lexically_normal()); }));
    }
    SUBCASE("a new file is found once it is saved")
    {
        const fs::path extra = f.project / "extra.py";
        s.setFile(main, std::string(kMain) + "import extra\nextra.go()\n", true);
        s.setFile(extra, "def go(): ...\n", false);
        REQUIRE(runUntil(f.queue, [&] { return s.diagnostics().contains(main.lexically_normal()); }));
        REQUIRE(base::writeFile(extra, "def go(): ...\n"));
        s.setFile(extra, "def go(): ...\n", true);
        REQUIRE(runUntil(f.queue, [&] { return !s.diagnostics().contains(main.lexically_normal()); }));
    }
    SUBCASE("symbols, semantic tokens, references and rename")
    {
        std::optional<std::vector<Symbol>> symbols;
        REQUIRE(s.symbols(f.project / "helper.py", [&](std::vector<Symbol> l) { symbols = std::move(l); }) != 0);
        REQUIRE(runUntil(f.queue, [&] { return symbols.has_value(); }));
        REQUIRE(symbols->size() == 1);
        CHECK(symbols->front().name == "helper_fn");
        CHECK(symbols->front().kind == SymbolKind::Function);

        std::optional<std::vector<SemanticToken>> tokens;
        REQUIRE(s.semanticTokens(main, [&](std::vector<SemanticToken> l) { tokens = std::move(l); }) != 0);
        REQUIRE(runUntil(f.queue, [&] { return tokens.has_value(); }));
        CHECK(!tokens->empty());
        CHECK(!s.semanticLegend().types.empty());

        std::optional<base::Result<WorkspaceEdit>> edit;
        REQUIRE(s.rename(main, {9, 2}, "assist", [&](base::Result<WorkspaceEdit> e) { edit = std::move(e); }) != 0);
        REQUIRE(runUntil(f.queue, [&] { return edit.has_value(); }));
        REQUIRE(*edit);
        CHECK((*edit)->files.contains(main.lexically_normal()));
        CHECK((*edit)->files.contains((f.project / "helper.py").lexically_normal()));
    }
}

TEST_CASE("The examples have no errors that ty finds")
{
    const std::optional<fs::path> ty = findTy();
    if (!ty)
    {
        MESSAGE("ty is not installed, skipped");
        return;
    }
    const test::TemporaryDirectory dir;
    const StubLayout layout = prepareStubs(kStubs, dir.path() / "cache").value();
    // JSON strings and lists are TOML too.
    const base::Json environment = tyConfiguration(layout, {})["environment"];
    std::string toml = "[environment]\n";
    for (const auto& [key, value] : environment.items())
        toml += key + " = " + value.dump() + "\n";
    toml += "[rules]\nunused-type-ignore-comment = \"ignore\"\n";
    REQUIRE(base::writeFile(dir.path() / "ty.toml", toml));
    for (const fs::directory_entry& entry : fs::directory_iterator(fs::path(B2OP_SOURCE_DIR) / "../../public/examples"))
    {
        // Each like a project of its own, where modules beside main.py are found.
        const fs::path project = dir.path() / "projects" / entry.path().stem();
        fs::create_directories(project);
        if (entry.is_directory())
            fs::copy(entry.path(), project, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        else
            fs::copy_file(entry.path(), project / "main.py");
        base::ProcessOptions options;
        options.program = *ty;
        options.arguments = {"check", "--config-file", base::pathToUtf8(dir.path() / "ty.toml"), "--output-format", "concise", "--project",
                             base::pathToUtf8(project), base::pathToUtf8(project)};
        const base::ProcessOutput output = base::runProcess(std::move(options), 60s).value();
        CAPTURE(output.output);
        CAPTURE(output.error);
        CHECK_MESSAGE(output.exitCode == 0, entry.path().filename().string());
    }
}
