#include "lsp/Stubs.h"

#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Sha256.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <regex>
#include <set>
#include <system_error>

namespace b2op::lsp
{

namespace fs = std::filesystem;

namespace
{

/// Changes when the layout changes, so old ones are not used.
constexpr std::string_view kLayoutVersion = "ty-1";

bool skippedInTypings(const fs::path& entry)
{
    const std::string name = base::pathToUtf8(entry.filename());
    return name == "stdlib" || name == "stubs" || name == "LICENSE.md" || name == "README.md" ||
           name == "pyproject.toml" || name.ends_with(".dist-info") || name == "__pycache__";
}

/// A fingerprint of every file below `root`: names, sizes and times.
std::string fingerprint(const fs::path& root)
{
    std::vector<std::string> lines;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
    {
        if (!it->is_regular_file(ec))
            continue;
        const auto time = it->last_write_time(ec).time_since_epoch().count();
        lines.push_back(fmt::format("{}|{}|{}", base::pathToUtf8(it->path().lexically_relative(root)),
                                    it->file_size(ec), static_cast<long long>(time)));
    }
    std::ranges::sort(lines);
    std::string all(kLayoutVersion);
    for (const std::string& line : lines)
        all += "\n" + line;
    return base::sha256Hex(all).substr(0, 16);
}

base::Result<> copyTree(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec)
        return base::fail(base::errors::kFileWrite, fmt::format("{}: {}", base::pathToUtf8(to), ec.message()),
                          {{"file", base::pathToUtf8(to)}});
    return {};
}

std::string pythonModuleName(const fs::path& entry)
{
    std::string name = base::pathToUtf8(entry.filename());
    for (const std::string_view suffix : {".pyi", ".py"})
    {
        if (name.ends_with(suffix))
            return name.substr(0, name.size() - suffix.size());
    }
    return name;
}

base::Result<> build(const fs::path& stubs, const fs::path& target)
{
    const fs::path typings = stubs / "typings";
    if (auto r = copyTree(typings / "stdlib", target / "typeshed" / "stdlib"); !r)
        return r;
    if (fs::exists(typings / "stubs"))
    {
        if (auto r = copyTree(typings / "stubs", target / "typeshed" / "stubs"); !r)
            return r;
    }

    const fs::path versionsFile = target / "typeshed" / "stdlib" / "VERSIONS";
    base::Result<std::string> versions = base::readFile(versionsFile);
    if (!versions)
        return base::fail(versions.error());
    std::set<std::string> known;
    for (const std::string_view line : base::splitLines(*versions))
    {
        const std::size_t colon = line.find(':');
        if (colon != std::string_view::npos && !line.starts_with('#'))
            known.insert(std::string(base::trim(line.substr(0, colon))));
    }
    std::string added = *versions;
    if (!added.empty() && added.back() != '\n')
        added += '\n';
    std::error_code ec;
    std::vector<fs::path> entries;
    for (const fs::directory_entry& entry : fs::directory_iterator(typings, ec))
        entries.push_back(entry.path());
    std::ranges::sort(entries);
    for (const fs::path& entry : entries)
    {
        if (skippedInTypings(entry))
            continue;
        if (auto r = copyTree(entry, target / "typeshed" / "stdlib" / entry.filename()); !r)
            return r;
        const std::string module = pythonModuleName(entry);
        if (known.insert(module).second)
            added += module + ": 3.0-\n";
    }
    if (auto r = base::writeFile(versionsFile, added); !r)
        return r;

    entries.clear();
    for (const fs::directory_entry& entry : fs::directory_iterator(stubs, ec))
        entries.push_back(entry.path());
    for (const fs::path& entry : entries)
    {
        if (entry.filename() == "typings" || entry.filename() == "__pycache__")
            continue;
        if (auto r = copyTree(entry, target / "extra" / entry.filename()); !r)
            return r;
    }
    fs::create_directories(target / "env" / "lib" / "python3.10" / "site-packages", ec);
    if (ec)
        return base::fail(base::errors::kFileWrite, ec.message(), {{"file", base::pathToUtf8(target / "env")}});
    return {};
}

constexpr std::array<std::string_view, 35> kPythonKeywords{
    "False", "None",   "True",    "and",      "as",       "assert", "async",  "await",    "break",
    "class", "continue", "def",   "del",      "elif",     "else",   "except", "finally",  "for",
    "from",  "global", "if",      "import",   "in",       "is",     "lambda", "nonlocal", "not",
    "or",    "pass",   "raise",   "return",   "try",      "while",  "with",   "yield",
};
constexpr std::array<std::string_view, 9> kRemoteModuleNames{"get",  "items", "age_ms", "send", "create_message",
                                                             "INT", "FLOAT", "BOOL",   "STR"};

} // namespace

base::Result<StubLayout> prepareStubs(const fs::path& stubs, const fs::path& cache)
{
    if (!fs::exists(stubs / "typings" / "stdlib" / "VERSIONS"))
        return base::fail(base::errors::kFileRead, base::pathToUtf8(stubs), {{"file", base::pathToUtf8(stubs)}});
    const fs::path target = cache / ("stubs-" + fingerprint(stubs));
    const StubLayout layout{target / "typeshed", target / "extra", target / "env"};
    std::error_code ec;
    if (fs::exists(target / "ready", ec))
        return layout;

    // Built beside, then renamed: a half-built layout is never used.
    const fs::path building = cache / fmt::format("building-{}", base::pathToUtf8(target.filename()));
    fs::remove_all(building, ec);
    if (auto r = build(stubs, building); !r)
    {
        fs::remove_all(building, ec);
        return base::fail(r.error());
    }
    if (auto r = base::writeFile(building / "ready", ""); !r)
        return base::fail(r.error());
    fs::remove_all(target, ec);
    fs::rename(building, target, ec);
    if (ec)
        return base::fail(base::errors::kFileWrite, ec.message(), {{"file", base::pathToUtf8(target)}});
    // Older layouts go.
    for (const fs::directory_entry& entry : fs::directory_iterator(cache, ec))
    {
        const std::string name = base::pathToUtf8(entry.path().filename());
        if (entry.path() != target && (name.starts_with("stubs-") || name.starts_with("building-")))
            fs::remove_all(entry.path(), ec);
    }
    return layout;
}

base::Json tyConfiguration(const StubLayout& layout, const fs::path& overlay)
{
    base::Json extra = base::Json::array();
    if (!overlay.empty())
        extra.push_back(base::pathToUtf8(overlay));
    extra.push_back(base::pathToUtf8(layout.extra));
    return {
        {"environment",
         {{"typeshed", base::pathToUtf8(layout.typeshed)},
          {"extra-paths", extra},
          {"python-version", "3.10"},
          {"python", base::pathToUtf8(layout.environment)}}},
        {"rules", {{"unused-type-ignore-comment", "ignore"}}},
    };
}

bool isRemoteAttributeName(std::string_view name)
{
    static const std::regex identifier("^[A-Za-z_][A-Za-z0-9_]*$");
    return std::regex_match(name.begin(), name.end(), identifier) && !name.starts_with('_') &&
           std::ranges::find(kPythonKeywords, name) == kPythonKeywords.end() &&
           std::ranges::find(kRemoteModuleNames, name) == kRemoteModuleNames.end();
}

std::string remoteStubText(std::string_view base, const std::vector<RemoteControl>& controls)
{
    std::set<std::string> seen;
    std::string lines;
    for (const RemoteControl& c : controls)
    {
        if (!isRemoteAttributeName(c.name) || !seen.insert(c.name).second)
            continue;
        std::string file = c.file;
        std::ranges::replace(file, '"', '\'');
        lines += fmt::format("{}: {}\n\"\"\"{} ``{}`` (id {}) in {}.\"\"\"\n", c.name, c.pythonType, c.kind, c.name,
                             c.id, file);
    }
    if (lines.empty())
        return std::string(base);
    std::string text(base);
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
        text.pop_back();
    return text + "\n\n# --- controls from the project's remote controller ---\n\n" + lines;
}

} // namespace b2op::lsp
