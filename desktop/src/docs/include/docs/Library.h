#pragma once

#include "base/Background.h"
#include "base/MainQueue.h"
#include "base/Result.h"
#include "docs/ApiModel.h"
#include "docs/Search.h"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::docs
{

struct Guide
{
    std::string id;
    /// Translation key below "docs.guideGroups".
    std::string group;
    std::string title;
    /// Without the parts for the web app; "::: api" lines are still in it.
    std::string markdown;
    /// "en" when the guide is not translated.
    std::string language;
};

struct Page
{
    std::string title;
    std::string markdown;
    /// Where to start; empty: at the top.
    std::string anchor;
};

/// Pages for context help, by page id (src/docs/blockHelp.ts).
struct HelpTable
{
    using Pages = std::map<std::string, std::string, std::less<>>;
    /// By block type; blocks that no page explains are missing.
    Pages blocks;
    /// By toolbox category.
    Pages categories;
    /// By panel or kind of editor.
    Pages places;

    /// Empty when there is none.
    static std::string find(const Pages& pages, std::string_view key);
};

/// All documentation in one language.
struct Content
{
    std::string language;
    std::vector<Guide> guides;
    std::shared_ptr<const Reference> reference;
    HelpTable help;
    SearchIndex search;

    const Guide* guide(std::string_view id) const;
    /// By page id, for guides also with an anchor ("guide:motors#section-2"); nothing if there is
    /// no such page.
    std::optional<Page> page(std::string_view id) const;
};

/// Reads the packages of `names` from the stubs folder. Blocking.
base::Result<std::shared_ptr<const Reference>> loadReference(const std::filesystem::path& stubs, const ReferenceNames& names);

/// Reads guides, stubs and docs.json from the resources folder. Blocking. `reference`: made
/// before, as it is the same in every language.
base::Result<Content> loadContent(const std::filesystem::path& resources, std::string_view language,
                                  std::shared_ptr<const Reference> reference = {});

/// The documentation, read on a thread of its own when it is first needed.
class Library
{
  public:
    Library(std::filesystem::path resources, base::MainQueue& queue);

    const std::filesystem::path& resources() const { return m_resources; }
    /// Starts reading unless this language is there or on its way. Until it is done, the content
    /// of the language before stays.
    void want(const std::string& language);
    /// Null until something was read.
    const Content* content() const { return m_content ? &*m_content : nullptr; }
    /// Why nothing could be read.
    const std::optional<base::Error>& error() const { return m_error; }
    /// Changes with the content.
    unsigned revision() const { return m_revision; }

  private:
    std::filesystem::path m_resources;
    base::MainQueue& m_queue;
    std::string m_wanted;
    std::optional<Content> m_content;
    std::optional<base::Error> m_error;
    unsigned m_revision = 0;
    std::shared_ptr<Library*> m_self = std::make_shared<Library*>(this);
    base::BackgroundThread m_thread; // last: it ends first
};

} // namespace b2op::docs
