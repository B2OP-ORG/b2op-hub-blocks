#include "docs/Examples.h"

#include "Text.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Strings.h"
#include "docs/Search.h"
#include "python/Tokenizer.h"

#include <algorithm>
#include <array>
#include <map>
#include <system_error>
#include <utility>

namespace b2op::docs
{

namespace fs = std::filesystem;

namespace
{

/// Names in the order they are explained to the user, and what in the code means them. A name
/// ending in '.' stands for the module and everything in it.
constexpr std::array<std::pair<std::string_view, std::string_view>, 13> kUses{{
    {"lpf2", "lpf2."},
    {"lpf2", "hub.ports."},
    {"lcd", "lvgl."},
    {"lcd", "hub.lcd."},
    {"lcd", "hub.video."},
    {"buttons", "hub.buttons."},
    {"imu", "hub.imu."},
    {"rgb_led", "hub.led."},
    {"power", "hub.powerOff"},
    {"battery", "hub.battery."},
    {"sd", "hub.sd_remount"},
    {"audio", "hub.audio."},
    {"net", "hub.net."},
}};

bool means(std::string_view name, std::string_view use)
{
    if (!use.ends_with('.'))
        return name == use || (name.starts_with(use) && name[use.size()] == '.');
    use.remove_suffix(1);
    return name == use || (name.starts_with(use) && name[use.size()] == '.');
}

} // namespace

std::string exampleTitle(std::string_view name)
{
    std::string_view base = name;
    if (const std::size_t dot = name.rfind('.'); dot != std::string_view::npos && dot + 1 < name.size())
        base = name.substr(0, dot);
    std::string words;
    const auto isUpper = [](char c) { return c >= 'A' && c <= 'Z'; };
    for (std::size_t i = 0; i < base.size(); ++i)
    {
        const char c = base[i];
        const bool gap = c == '_' || c == '-' || isSpace(c);
        if ((gap || (isUpper(c) && i > 0 && isWord(base[i - 1]) && !isUpper(base[i - 1]) && base[i - 1] != '_')) && !words.empty() &&
            words.back() != ' ')
            words += ' ';
        if (!gap)
            words += isUpper(c) ? static_cast<char>(c - 'A' + 'a') : c;
    }
    while (words.ends_with(' '))
        words.pop_back();
    if (words.empty())
        return std::string(name);
    if (words[0] >= 'a' && words[0] <= 'z')
        words[0] = static_cast<char>(words[0] - 'a' + 'A');
    return words;
}

std::string exampleDescription(std::string_view source)
{
    std::string_view rest = trimStart(source);
    if (rest.starts_with("#!"))
        rest = trimStart(rest.substr(std::min(rest.find('\n'), rest.size())));
    for (const std::string_view quotes : {"\"\"\"", "'''"})
    {
        if (!rest.starts_with(quotes))
            continue;
        const std::string_view text = trimStart(rest.substr(3));
        return std::string(trimBoth(text.substr(0, std::min(text.find('\n'), text.find(quotes)))));
    }
    if (rest.starts_with('#'))
        return std::string(trimBoth(rest.substr(1, std::min(rest.find('\n'), rest.size()) - 1)));
    return {};
}

std::vector<std::string> neededFeatures(std::string_view source)
{
    using python::Token;
    const std::u32string text = python::toCodePoints(source);
    std::vector<std::u32string_view> lines;
    for (std::size_t begin = 0; begin <= text.size();)
    {
        const std::size_t end = std::min(text.find(U'\n', begin), text.size());
        lines.push_back(std::u32string_view(text).substr(begin, end - begin));
        begin = end + 1;
    }
    // Dotted names, and the text at the start of strings.
    std::vector<std::string> names;
    bool sd = false;
    std::string name;
    bool dotted = false;
    std::uint32_t line = 0;
    Token before = Token::Text;
    const auto finish = [&] {
        if (!name.empty())
            names.push_back(std::exchange(name, {}));
        dotted = false;
    };
    for (const python::Span& span : python::tokenize(source))
    {
        std::string piece;
        for (const char32_t c : lines[span.line].substr(span.start, span.length))
            piece += c < 0x80 ? static_cast<char>(c) : '?';
        if (span.line != std::exchange(line, span.line))
            finish();
        if (span.token == Token::Decorator && piece.starts_with('@'))
            piece.erase(0, 1);
        // A decorator is one piece with its dots.
        const auto inName = [&](char c) { return isWord(c) || (c == '.' && span.token == Token::Decorator); };
        const bool isName = !piece.empty() && std::ranges::all_of(piece, inName) && !(piece[0] >= '0' && piece[0] <= '9') &&
                            span.token != Token::String && span.token != Token::Comment;
        if (isName)
        {
            if (!dotted)
                finish();
            name += piece;
            dotted = false;
        }
        else if (piece == "." && !name.empty())
        {
            name += '.';
            dotted = true;
        }
        else
        {
            finish();
            const std::size_t start = piece.find_first_not_of("rbfuRBFU");
            if (span.token == Token::String && before != Token::String && start != std::string::npos)
            {
                std::string_view path = std::string_view(piece).substr(start);
                while (path.starts_with('"') || path.starts_with('\''))
                    path.remove_prefix(1);
                sd = sd || path == "/sd" || path.starts_with("/sd/") || path.starts_with("/sd\"") || path.starts_with("/sd'");
            }
        }
        before = span.token;
    }
    finish();
    std::vector<std::string> needs;
    for (const auto& [feature, use] : kUses)
    {
        const bool used = (feature == "sd" && sd) || std::ranges::any_of(names, [&](const std::string& n) { return means(n, use); });
        if (used && !std::ranges::contains(needs, feature))
            needs.emplace_back(feature);
    }
    return needs;
}

base::Result<std::vector<Example>> loadExamples(const fs::path& folder)
{
    std::map<std::string, Example, std::less<>> found;
    std::error_code ec;
    auto it = fs::recursive_directory_iterator(folder, ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        const std::string name = base::pathToUtf8(it->path().filename());
        if (name.starts_with('.') || name == "__pycache__")
        {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file())
            continue;
        base::Result<std::string> content = base::readFile(it->path());
        if (!content)
            return base::fail(std::move(content.error()));
        std::erase(*content, '\r');
        std::string path = base::pathToUtf8(it->path().lexically_relative(folder));
        std::ranges::replace(path, '\\', '/');
        const std::size_t slash = path.find('/');
        Example& example = found[path.substr(0, slash)];
        example.folder = slash != std::string::npos;
        example.files.push_back({example.folder ? path.substr(slash + 1) : path, std::move(*content)});
    }
    if (ec)
        return base::fail(base::errors::kFileRead, base::pathToUtf8(folder) + ": " + ec.message(), {{"file", base::pathToUtf8(folder)}});
    std::vector<Example> examples;
    for (auto& [id, example] : found)
    {
        example.id = id;
        example.title = exampleTitle(id);
        std::ranges::sort(example.files, {}, [](const Example::File& f) { return std::pair(f.path != "main.py", f.path); });
        example.description = exampleDescription(example.files.front().content);
        std::string all;
        for (const Example::File& file : example.files)
        {
            if (file.path.ends_with(".py"))
                all += file.content + "\n";
        }
        example.needs = neededFeatures(all);
        examples.push_back(std::move(example));
    }
    std::ranges::sort(examples, {}, [](const Example& e) { return folded(e.title); });
    return examples;
}

} // namespace b2op::docs
