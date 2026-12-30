#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Search in the documentation: guide titles, headings and text, names and docstrings of the
// reference. Capital letters and accents do not matter, so "nagyitas" finds "Nagyítás".
namespace b2op::docs
{

struct Content;

/// Lower case without accents (Latin letters). `origins`, if given, gets the place in `text` of
/// every byte of the result.
std::string folded(std::string_view text, std::vector<std::size_t>* origins = nullptr);

struct SearchResult
{
    /// Page id with the place on the page: "guide:motors#section-3", "api:hub.lcd#on".
    std::string page;
    /// The heading or the full name.
    std::string label;
    /// The guide a heading is in; empty for guides themselves and for the reference.
    std::string guide;
    /// Text around the first match, or the first sentence of the docstring.
    std::string detail;
    bool isGuide = false;
};

class SearchIndex
{
  public:
    SearchIndex() = default;
    explicit SearchIndex(const Content& content);

    /// Everything with all words of the query, best first.
    std::vector<SearchResult> find(std::string_view query, std::size_t limit = 60) const;

  private:
    struct Entry
    {
        SearchResult shown;
        /// Guides: the text of the section. Reference: the docstring in one line.
        std::string text;
        std::string foldedLabel;
        std::string foldedGuide;
        std::string foldedText;
    };
    void add(SearchResult shown, std::string text);
    std::vector<Entry> m_entries;
};

} // namespace b2op::docs
