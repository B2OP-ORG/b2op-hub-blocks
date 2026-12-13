#include "ProjectSearch.h"

#include "LanguageUi.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Project.h"

#include <algorithm>

namespace b2op::ui
{

using i18n::tr;

namespace
{

/// Text before a match that the preview keeps; more is cut off at the start.
constexpr std::size_t kContextBefore = 30;
/// The longest preview, in bytes.
constexpr std::size_t kPreviewLength = 250;

bool isContinuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

/// Lines at the start that the editor does not show: the header of blocks and scene files.
std::size_t headerLines(const project::Project& project, const project::ProjectFile& file)
{
    std::string_view header;
    if (project::isSceneFile(file))
        header = project::splitSceneHeader(file.content).header;
    else if (project.mode(file) == project::FileMode::Blocks)
        header = project::splitBlocksHeader(file.content).header;
    return header.empty() ? 0 : 1 + static_cast<std::size_t>(std::ranges::count(header, '\n'));
}

ProjectSearch::Match previewOf(std::string_view content, SearchMatch found)
{
    ProjectSearch::Match result;
    std::string_view line = lsp::lineOf(content, found.range.start.line);
    if (line.ends_with('\r'))
        line.remove_suffix(1);
    std::size_t from = std::min(lsp::offsetOf(line, {0, found.range.start.column}), line.size());
    std::size_t to = std::min(lsp::offsetOf(line, {0, found.range.end.column}), line.size());
    // Leading indentation says nothing; a long start is cut to some context.
    std::size_t start = line.find_first_not_of(" \t");
    start = std::min(start == std::string_view::npos ? line.size() : start, from);
    std::string prefix;
    if (from - start > kContextBefore)
    {
        start = from - kContextBefore;
        while (start < from && isContinuation(line[start]))
            ++start;
        prefix = "…";
    }
    std::size_t end = std::max(to, std::min(line.size(), start + kPreviewLength));
    while (end < line.size() && isContinuation(line[end]))
        ++end;
    result.preview = prefix + std::string(line.substr(start, end - start));
    result.from = prefix.size() + from - start;
    result.to = prefix.size() + to - start;
    result.match = std::move(found);
    return result;
}

} // namespace

ProjectSearch::MatchKey ProjectSearch::keyOf(const FileResult& file, const Match& match) const
{
    return {file.project, file.path, match.match.range.start, match.preview.substr(match.from, match.to - match.from)};
}

void ProjectSearch::update()
{
    project::Workbench& bench = m_ui.bench();
    bool stale = m_stale || !(m_searched == options) || m_revisions.size() != bench.projects().size();
    for (const auto& open : bench.projects())
    {
        const auto it = m_revisions.find(open->id());
        stale = stale || it == m_revisions.end() || it->second != open->revision();
    }
    if (!stale)
        return;
    // Dismissed results come back with another search; a new replacement is the same search.
    SearchQuery before = m_searched.query;
    before.preserveCase = options.query.preserveCase;
    if (!(before == options.query) || m_searched.include != options.include || m_searched.exclude != options.exclude)
    {
        m_dismissedFiles.clear();
        m_dismissedMatches.clear();
    }
    m_searched = options;
    m_stale = false;
    search();
}

void ProjectSearch::search()
{
    project::Workbench& bench = m_ui.bench();
    m_revisions.clear();
    m_results.clear();
    m_total = 0;
    m_error.clear();
    m_limited = false;
    ++m_revision;
    for (const auto& open : bench.projects())
    {
        m_revisions[open->id()] = open->revision();
        if (options.query.text.empty())
            continue;
        const project::Project& project = open->project();
        for (const project::ProjectFile& file : project.files)
        {
            if (file.binary || m_dismissedFiles.contains({open->id(), file.path}))
                continue;
            if (!options.include.empty() && !matchesGlobs(file.path, options.include))
                continue;
            if (!options.exclude.empty() && matchesGlobs(file.path, options.exclude))
                continue;
            base::Result<std::vector<SearchMatch>> found =
                findMatches(file.content, options.query, options.replacement, kFileLimit);
            if (!found)
            {
                m_error = tr("desktop.search.badPattern");
                m_results.clear();
                m_total = 0;
                return;
            }
            m_limited = m_limited || found->size() >= kFileLimit;
            const std::size_t hidden = headerLines(project, file);
            FileResult result{.project = open->id(),
                              .path = file.path,
                              .disk = m_ui.pathOf(open->id(), file.path).lexically_normal(),
                              .readOnly = open->isReadOnly() || hidden > 0,
                              .matches = {}};
            for (SearchMatch& m : *found)
            {
                // The header is data that only the program reads.
                if (m.range.start.line < hidden)
                    continue;
                Match match = previewOf(file.content, std::move(m));
                if (!m_dismissedMatches.contains(keyOf(result, match)))
                    result.matches.push_back(std::move(match));
            }
            if (result.matches.empty())
                continue;
            m_total += result.matches.size();
            m_results.push_back(std::move(result));
        }
    }
}

std::size_t ProjectSearch::replaceable() const
{
    std::size_t count = 0;
    for (const FileResult& file : m_results)
        count += file.readOnly ? 0 : file.matches.size();
    return count;
}

std::size_t ProjectSearch::replaceableFiles() const
{
    return static_cast<std::size_t>(std::ranges::count(m_results, false, &FileResult::readOnly));
}

void ProjectSearch::replace(const FileResult& result, const std::vector<const Match*>& matches)
{
    project::Workbench& bench = m_ui.bench();
    const project::OpenProject* open = bench.find(result.project);
    const project::ProjectFile* file = open ? open->project().file(result.path) : nullptr;
    if (!file || result.readOnly || open->isReadOnly() || matches.empty())
        return;
    std::vector<SearchMatch> edits;
    for (const Match* m : matches)
        edits.push_back(m->match);
    bench.setText(result.project, result.path, replaceMatches(file->content, edits), false);
}

void ProjectSearch::replaceMatch(std::size_t file, std::size_t match)
{
    if (file >= m_results.size() || match >= m_results[file].matches.size())
        return;
    replace(m_results[file], {&m_results[file].matches[match]});
    changed();
}

void ProjectSearch::replaceFile(std::size_t file)
{
    if (file >= m_results.size())
        return;
    std::vector<const Match*> all;
    for (const Match& m : m_results[file].matches)
        all.push_back(&m);
    replace(m_results[file], all);
    changed();
}

void ProjectSearch::replaceAll()
{
    for (const FileResult& result : m_results)
    {
        std::vector<const Match*> all;
        for (const Match& m : result.matches)
            all.push_back(&m);
        replace(result, all);
    }
    changed();
}

void ProjectSearch::dismissMatch(std::size_t file, std::size_t match)
{
    if (file >= m_results.size() || match >= m_results[file].matches.size())
        return;
    m_dismissedMatches.insert(keyOf(m_results[file], m_results[file].matches[match]));
    changed();
}

void ProjectSearch::dismissFile(std::size_t file)
{
    if (file >= m_results.size())
        return;
    m_dismissedFiles.insert({m_results[file].project, m_results[file].path});
    changed();
}

void ProjectSearch::clear()
{
    options.query.text.clear();
    changed();
}

void ProjectSearch::changed()
{
    m_stale = true;
    update();
}

std::vector<lsp::Range> ProjectSearch::rangesIn(const std::filesystem::path& disk) const
{
    std::vector<lsp::Range> ranges;
    const std::filesystem::path normal = disk.lexically_normal();
    for (const FileResult& file : m_results)
    {
        if (file.disk != normal)
            continue;
        for (const Match& m : file.matches)
            ranges.push_back(m.match.range);
    }
    return ranges;
}

} // namespace b2op::ui
