#include "firmware/Catalog.h"

#include "base/Http.h"
#include "firmware/ErrorKeys.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace b2op::firmware
{

using base::Json;

namespace
{

std::string text(const Json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

/// Lower case, letters and digits only: "ESP32-S3" and "esp32s3" are the same.
std::string squash(std::string_view s)
{
    std::string out;
    for (const char c : s)
        if (std::isalnum(static_cast<unsigned char>(c)))
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::vector<std::string> searchTokens(std::string_view query)
{
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= query.size())
    {
        const std::size_t end = query.find_first_of(" \t\n", start);
        const std::string word = squash(query.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
        if (!word.empty())
            out.push_back(word);
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    return out;
}

/// localeCompare with numeric on, case ignored: numbers by value ("v2" before "v10").
bool byName(std::string_view a, std::string_view b)
{
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size())
    {
        if (std::isdigit(static_cast<unsigned char>(a[i])) && std::isdigit(static_cast<unsigned char>(b[j])))
        {
            std::size_t ei = i;
            std::size_t ej = j;
            while (ei < a.size() && std::isdigit(static_cast<unsigned char>(a[ei])))
                ++ei;
            while (ej < b.size() && std::isdigit(static_cast<unsigned char>(b[ej])))
                ++ej;
            const unsigned long long x = std::stoull(std::string(a.substr(i, ei - i)));
            const unsigned long long y = std::stoull(std::string(b.substr(j, ej - j)));
            if (x != y)
                return x < y;
            i = ei;
            j = ej;
            continue;
        }
        const int x = std::tolower(static_cast<unsigned char>(a[i]));
        const int y = std::tolower(static_cast<unsigned char>(b[j]));
        if (x != y)
            return x < y;
        ++i;
        ++j;
    }
    return a.size() - i < b.size() - j;
}

} // namespace

std::array<int, 3> parseSemver(std::string_view version)
{
    if (version.starts_with('v'))
        version.remove_prefix(1);
    std::array<int, 3> out{0, 0, 0};
    for (int k = 0; k < 3 && !version.empty(); ++k)
    {
        const std::size_t dot = version.find('.');
        const std::string_view piece = version.substr(0, dot);
        int n = 0;
        bool ok = !piece.empty();
        for (const char c : piece)
        {
            if (!std::isdigit(static_cast<unsigned char>(c)))
            {
                ok = false;
                break;
            }
            n = n * 10 + (c - '0');
        }
        // Number("7-dirty") is NaN in the web app: 0.
        out[static_cast<std::size_t>(k)] = ok ? n : 0;
        if (dot == std::string_view::npos)
            break;
        version.remove_prefix(dot + 1);
    }
    return out;
}

bool isNewer(std::string_view latest, std::string_view current)
{
    return parseSemver(latest) > parseSemver(current);
}

bool isDevBuild(std::string_view version)
{
    return version.find("dirty") != std::string_view::npos || version.find('+') != std::string_view::npos;
}

std::string Entry::manifestOf(std::string_view version) const
{
    for (const auto& [v, url] : versions)
        if (v == version)
            return url;
    return version == latestVersion ? manifestUrl : std::string();
}

Catalog Catalog::parse(const Json& json, std::string_view url)
{
    Catalog c;
    if (!json.is_object())
        return c;
    for (const auto& [board, revisions] : json.items())
    {
        if (!revisions.is_object())
            continue;
        for (const auto& [revision, e] : revisions.items())
        {
            if (!e.is_object() || text(e, "latestFwVersion").empty() || text(e, "manifestFile").empty())
                continue;
            Entry entry;
            entry.board = board;
            entry.revision = revision;
            entry.latestVersion = text(e, "latestFwVersion");
            entry.manifestUrl = base::resolveUrl(url, text(e, "manifestFile"));
            if (const auto v = e.find("versions"); v != e.end() && v->is_object())
            {
                for (const auto& [version, manifest] : v->items())
                    if (manifest.is_string())
                        entry.versions.emplace_back(version, base::resolveUrl(url, manifest.get<std::string>()));
                std::ranges::sort(entry.versions, [](const auto& a, const auto& b) { return parseSemver(a.first) < parseSemver(b.first); });
            }
            entry.folder = text(e, "folder");
            entry.description = text(e, "description");
            entry.prepare = text(e, "prepare");
            entry.bootHint = text(e, "bootHint");
            entry.category = text(e, "category");
            if (const auto a = e.find("aliases"); a != e.end() && a->is_array())
                for (const Json& alias : *a)
                    if (alias.is_string())
                        entry.aliases.push_back(alias.get<std::string>());
            c.m_entries.push_back(std::move(entry));
        }
    }
    return c;
}

const Entry* Catalog::find(std::string_view board, std::string_view revision) const
{
    const auto it = std::ranges::find_if(m_entries, [&](const Entry& e) { return e.board == board && e.revision == revision; });
    return it == m_entries.end() ? nullptr : &*it;
}

std::vector<std::string> Catalog::boards() const
{
    std::vector<std::string> out;
    for (const Entry& e : m_entries)
        if (std::ranges::find(out, e.board) == out.end())
            out.push_back(e.board);
    return out;
}

std::vector<const Entry*> Catalog::revisions(std::string_view board) const
{
    std::vector<const Entry*> out;
    for (const Entry& e : m_entries)
        if (e.board == board)
            out.push_back(&e);
    return out;
}

std::vector<Catalog::Group> Catalog::groups(std::string_view query) const
{
    const std::vector<std::string> tokens = searchTokens(query);
    std::vector<Group> groups;
    for (const std::string& board : boards())
    {
        const std::vector<const Entry*> revs = revisions(board);
        std::string category(kOtherCategory);
        for (const Entry* e : revs)
            if (!e->category.empty())
            {
                category = e->category;
                break;
            }
        std::vector<std::string> aliases;
        for (const Entry* e : revs)
            for (const std::string& a : e->aliases)
                if (std::ranges::find(aliases, a) == aliases.end())
                    aliases.push_back(a);
        std::vector<std::string> matched = aliases;
        if (!tokens.empty())
        {
            std::vector<std::string> fields{squash(board), squash(category)};
            for (const Entry* e : revs)
                fields.push_back(squash(e->description));
            std::vector<std::string> squashed;
            for (const std::string& a : aliases)
                squashed.push_back(squash(a));
            const auto inFields = [&](const std::string& t) { return std::ranges::any_of(fields, [&](const std::string& f) { return f.find(t) != std::string::npos; }); };
            const auto hit = [&](const std::string& t) {
                return inFields(t) || std::ranges::any_of(squashed, [&](const std::string& a) { return a.find(t) != std::string::npos; });
            };
            if (!std::ranges::all_of(tokens, hit))
                continue;
            // Aliases with every word, else those with a word the name and description lack.
            std::vector<std::string> all;
            for (std::size_t i = 0; i < aliases.size(); ++i)
                if (std::ranges::all_of(tokens, [&](const std::string& t) { return squashed[i].find(t) != std::string::npos; }))
                    all.push_back(aliases[i]);
            if (!all.empty())
                matched = all;
            else
            {
                matched.clear();
                for (std::size_t i = 0; i < aliases.size(); ++i)
                    if (std::ranges::any_of(tokens, [&](const std::string& t) { return !inFields(t) && squashed[i].find(t) != std::string::npos; }))
                        matched.push_back(aliases[i]);
            }
        }
        auto group = std::ranges::find(groups, category, &Group::category);
        if (group == groups.end())
        {
            groups.push_back({category, {}});
            group = std::prev(groups.end());
        }
        group->boards.push_back({board, category, aliases, matched});
    }
    std::ranges::sort(groups, [](const Group& a, const Group& b) {
        if (a.category == kOtherCategory || b.category == kOtherCategory)
            return b.category == kOtherCategory && a.category != kOtherCategory;
        return byName(a.category, b.category);
    });
    for (Group& g : groups)
        std::ranges::sort(g.boards, [](const Board& a, const Board& b) { return byName(a.board, b.board); });
    return groups;
}

bool Manifest::verifiable() const
{
    return !parts.empty() && std::ranges::all_of(parts, [](const Part& p) { return p.sha256.has_value(); });
}

base::Result<Manifest> parseManifest(const Json& json, std::string_view url)
{
    if (!json.is_object() || !json.contains("builds") || !json["builds"].is_array() || json["builds"].empty())
        return base::fail(errors::kBadManifest, "no builds", {{"url", std::string(url)}});
    const Json& build = json["builds"][0];
    Manifest m;
    m.name = text(json, "name");
    m.version = text(json, "version");
    m.chipFamily = text(build, "chipFamily");
    if (m.chipFamily.empty() || !build.contains("parts") || !build["parts"].is_array() || build["parts"].empty())
        return base::fail(errors::kBadManifest, "no chip or parts", {{"url", std::string(url)}});
    for (const Json& p : build["parts"])
    {
        if (!p.is_object() || text(p, "path").empty() || !p.contains("offset") || !p["offset"].is_number_unsigned())
            return base::fail(errors::kBadManifest, "bad part", {{"url", std::string(url)}});
        Part part;
        part.path = text(p, "path");
        // No way out of the folder of the manifest.
        if (part.path.find("..") != std::string::npos)
            return base::fail(errors::kBadManifest, "bad path " + part.path, {{"url", std::string(url)}});
        part.url = base::resolveUrl(url, part.path);
        part.offset = p["offset"].get<std::uint32_t>();
        if (const std::string sha = text(p, "sha256"); sha.size() == 64)
            part.sha256 = sha;
        if (p.contains("size") && p["size"].is_number_unsigned())
            part.size = p["size"].get<std::uint64_t>();
        m.parts.push_back(std::move(part));
    }
    return m;
}

std::string chipArgument(std::string_view chipFamily)
{
    std::string out;
    for (const char c : chipFamily)
        if (std::isalnum(static_cast<unsigned char>(c)))
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

} // namespace b2op::firmware
