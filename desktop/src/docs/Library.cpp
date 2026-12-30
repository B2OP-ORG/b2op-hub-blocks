#include "docs/Library.h"

#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Json.h"
#include "base/Strings.h"
#include "docs/Pages.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace b2op::docs
{

namespace fs = std::filesystem;

namespace
{

base::Result<std::shared_ptr<const Reference>> loadReference(const fs::path& stubs, const ReferenceNames& names)
{
    // Only the packages shown: lvgl.pyi alone is larger than all of them.
    std::vector<fs::path> files;
    std::error_code ec;
    for (const std::string& root : names.roots)
    {
        for (const char* ending : {".py", ".pyi"})
        {
            if (const fs::path file = stubs / base::pathFromUtf8(root + ending); fs::is_regular_file(file, ec))
                files.push_back(file);
        }
        for (auto it = fs::recursive_directory_iterator(stubs / base::pathFromUtf8(root), ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec))
        {
            if (it->path().extension() == ".pyi" || it->path().extension() == ".py")
                files.push_back(it->path());
        }
    }
    if (files.empty())
        return base::fail(base::errors::kFileRead, base::pathToUtf8(stubs), {{"file", base::pathToUtf8(stubs)}});
    std::ranges::sort(files);
    std::vector<std::pair<std::string, std::string>> sources;
    for (const fs::path& file : files)
    {
        base::Result<std::string> source = base::readFile(file);
        if (!source)
            return base::fail(std::move(source.error()));
        std::string name = base::pathToUtf8(file.lexically_relative(stubs));
        std::ranges::replace(name, '\\', '/');
        sources.emplace_back(std::move(name), std::move(*source));
    }
    return std::make_shared<const Reference>(sources, names);
}

} // namespace

std::string HelpTable::find(const Pages& pages, std::string_view key)
{
    const auto found = pages.find(key);
    return found == pages.end() ? std::string() : found->second;
}

const Guide* Content::guide(std::string_view id) const
{
    const auto found = std::ranges::find(guides, id, &Guide::id);
    return found == guides.end() ? nullptr : &*found;
}

std::optional<Page> Content::page(std::string_view id) const
{
    if (id.starts_with("guide:"))
    {
        const std::size_t hash = std::min(id.find('#'), id.size());
        const Guide* found = guide(id.substr(6, hash - 6));
        if (!found)
            return std::nullopt;
        return Page{found->title, expandGuide(found->markdown, *reference), std::string(id.substr(std::min(hash + 1, id.size())))};
    }
    const std::optional<Target> target = parseTarget(id);
    const Module* module = target ? reference->module(target->module) : nullptr;
    if (!module)
        return std::nullopt;
    return Page{module->title, modulePage(*module, *reference), target->member.empty() ? std::string() : anchorFor(target->member)};
}

base::Result<Content> loadContent(const fs::path& resources, std::string_view language, std::shared_ptr<const Reference> reference)
{
    const fs::path structure = resources / "generated" / "docs.json";
    const base::Result<base::Json> json = base::readJsonFile(structure);
    if (!json)
        return base::fail(json.error());
    Content content{.language = std::string(language), .guides = {}, .reference = std::move(reference), .help = {}, .search = {}};
    try
    {
        if (!content.reference)
        {
            ReferenceNames names{.roots = json->at("roots").get<std::vector<std::string>>(), .titles = {}};
            for (const auto& [name, title] : json->at("titles").items())
                names.titles[name] = title.get<std::string>();
            auto made = loadReference(resources / "stubs", names);
            if (!made)
                return base::fail(std::move(made.error()));
            content.reference = std::move(*made);
        }
        const base::Json& help = json->at("help");
        for (const auto& [key, pages] : {std::pair("blocks", &content.help.blocks), std::pair("categories", &content.help.categories),
                                         std::pair("places", &content.help.places)})
        {
            for (const auto& [name, page] : help.at(key).items())
                (*pages)[name] = page.get<std::string>();
        }
        for (const base::Json& group : json->at("guides"))
        {
            for (const base::Json& entry : group.at("ids"))
            {
                const std::string id = entry.get<std::string>();
                Guide guide{.id = id, .group = group.at("group").get<std::string>(), .title = {}, .markdown = {}, .language = content.language};
                const auto read = [&](const std::string& from) {
                    return base::readFile(resources / "guides" / base::pathFromUtf8(from) / base::pathFromUtf8(id + ".md"));
                };
                base::Result<std::string> text = read(guide.language);
                if (!text)
                {
                    guide.language = "en";
                    text = read(guide.language);
                }
                if (!text)
                    return base::fail(std::move(text.error()));
                std::erase(*text, '\r');
                guide.markdown = withoutWebParts(*text);
                guide.title = titleOf(guide.markdown, id);
                content.guides.push_back(std::move(guide));
            }
        }
    }
    catch (const base::Json::exception& e)
    {
        return base::fail(base::errors::kInvalidJson, base::pathToUtf8(structure) + ": " + e.what());
    }
    content.search = SearchIndex(content);
    return content;
}

Library::Library(fs::path resources, base::MainQueue& queue) : m_resources(std::move(resources)), m_queue(queue) {}

void Library::want(const std::string& language)
{
    if (m_wanted == language)
        return;
    m_wanted = language;
    m_thread.post([language, resources = m_resources, reference = m_content ? m_content->reference : nullptr, &queue = m_queue,
                   self = std::weak_ptr(m_self)]() mutable {
        queue.post([self, language, content = loadContent(resources, language, std::move(reference))]() mutable {
            const std::shared_ptr<Library*> library = self.lock();
            if (!library || (*library)->m_wanted != language)
                return;
            Library& l = **library;
            l.m_error.reset();
            if (content)
                l.m_content = std::move(*content);
            else
                l.m_error = std::move(content.error());
            ++l.m_revision;
        });
    });
}

} // namespace b2op::docs
