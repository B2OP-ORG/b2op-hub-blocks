#pragma once

#include "TextSearch.h"
#include "lsp/Text.h"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace b2op::ui
{

class LanguageUi;

/// What the search panel looks for, and where.
struct ProjectSearchOptions
{
    SearchQuery query;
    std::string replacement;
    /// Comma-separated glob patterns, see matchesGlobs(); empty for every file.
    std::string include;
    std::string exclude;
    bool operator==(const ProjectSearchOptions&) const = default;
};

/// The search in every text file of the open projects: its results follow the files as they
/// change, and replacements go into the projects. The search panel shows it, the editors
/// highlight its matches.
class ProjectSearch
{
  public:
    explicit ProjectSearch(LanguageUi& ui) : m_ui(ui) {}

    struct Match
    {
        /// In the whole file, header lines included.
        SearchMatch match;
        /// The line around the match, shortened; the match is preview[from, to).
        std::string preview;
        std::size_t from = 0;
        std::size_t to = 0;
    };
    struct FileResult
    {
        int project = 0;
        std::string path;
        std::filesystem::path disk;
        /// In a project that cannot be changed, or Python generated from blocks or a scene.
        bool readOnly = false;
        std::vector<Match> matches;
    };

    ProjectSearchOptions options;

    /// Searches again if the options or a project changed.
    void update();
    unsigned revision() const { return m_revision; }
    const std::vector<FileResult>& results() const { return m_results; }
    /// Matches in the results; without the dismissed ones.
    std::size_t total() const { return m_total; }
    /// Matches that a replacement can change.
    std::size_t replaceable() const;
    std::size_t replaceableFiles() const;
    /// A text for the user when the pattern cannot be used.
    const std::string& error() const { return m_error; }
    /// Some files had more matches than are shown.
    bool limited() const { return m_limited; }

    void replaceMatch(std::size_t file, std::size_t match);
    void replaceFile(std::size_t file);
    void replaceAll();
    /// Leaves a match or a file out of the results and the replacements, until the options change.
    void dismissMatch(std::size_t file, std::size_t match);
    void dismissFile(std::size_t file);
    /// Empties the search text and with it the results.
    void clear();

    /// Ranges of the matches in a file, in the whole file.
    std::vector<lsp::Range> rangesIn(const std::filesystem::path& disk) const;

    static constexpr std::size_t kFileLimit = 2000;

  private:
    using FileKey = std::pair<int, std::string>;
    using MatchKey = std::tuple<int, std::string, lsp::Position, std::string>;
    MatchKey keyOf(const FileResult& file, const Match& match) const;
    void search();
    void replace(const FileResult& file, const std::vector<const Match*>& matches);
    void changed();

    LanguageUi& m_ui;
    ProjectSearchOptions m_searched;
    std::map<int, unsigned> m_revisions;
    std::vector<FileResult> m_results;
    std::size_t m_total = 0;
    std::string m_error;
    bool m_limited = false;
    bool m_stale = true;
    unsigned m_revision = 0;
    std::set<FileKey> m_dismissedFiles;
    std::set<MatchKey> m_dismissedMatches;
};

} // namespace b2op::ui
