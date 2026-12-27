#pragma once

#include "device/ConsoleLog.h"

#include <imgui.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace b2op::ui
{

/// Shows the lines of the console: wrapped, with their colours, with text that can be selected
/// and searched. Draws only what is visible, so that thousands of lines cost nothing.
class ConsoleView
{
  public:
    explicit ConsoleView(const device::ConsoleLog& log) : m_log(log) {}

    struct Options
    {
        /// Only lines of this device and those without one; empty for all.
        std::string device;
        bool times = false;
        /// Name in front of each line, if several devices are mixed.
        std::function<std::string(const std::string& device)> name;
        /// `File "main.py", line 4` in a traceback opens that place; false if there is none.
        std::function<bool(const std::string& device, const std::string& file, int line)> openSource;
    };

    /// A traceback's place in a line: `File "…", line N`, in characters of the line.
    struct SourceLink
    {
        int begin = 0;
        int end = 0;
        std::string file;
        int line = 0;
    };
    static std::optional<SourceLink> sourceLink(std::string_view text);
    /// Fills the rest of the window. True when it was clicked without selecting anything.
    bool draw(const Options& options);

    // ── Search ───────────────────────────────────────────────────────────────────────────

    void setQuery(const std::string& query);
    std::size_t matches() const { return m_matches.size(); }
    /// Counts from one; 0 without a match.
    std::size_t currentMatch() const { return m_matches.empty() ? 0 : m_current + 1; }
    /// Next or previous match, around the end.
    void showMatch(int direction);

    // ── Text ─────────────────────────────────────────────────────────────────────────────

    /// Selected text, or an empty one.
    std::string selection() const;
    /// All lines that are shown.
    std::string text() const;

    bool isAtEnd() const { return m_follow; }
    void goToEnd() { m_follow = true; }

  private:
    /// Place in the text. Columns count characters, not bytes.
    struct Place
    {
        std::uint64_t line = 0;
        int column = 0;
        friend auto operator<=>(const Place&, const Place&) = default;
    };
    struct Item
    {
        /// Index in the log.
        std::size_t line = 0;
        std::uint64_t number = 0;
        /// Characters of the line, and of what is shown before it.
        int columns = 0;
        int prefix = 0;
        /// Row of the whole view where it begins.
        int row = 0;
    };
    struct Match
    {
        std::uint64_t line = 0;
        int column = 0;
        int length = 0;
        friend bool operator==(const Match&, const Match&) = default;
    };

    void layout(const Options& options, int columns);
    void search();
    std::string prefix(const device::ConsoleLine& line) const;
    void drawRow(const Item& item, int row, ImVec2 at, float advance, float height);
    Place placeAt(ImVec2 position, ImVec2 origin, float advance, float height) const;
    void handleMouse(ImVec2 origin, float advance, float height, bool& clicked);
    /// The link at a place of the text, if any.
    std::optional<std::pair<const device::ConsoleLine*, SourceLink>> linkAt(const Place& place) const;
    std::pair<Place, Place> selected() const;

    const device::ConsoleLog& m_log;
    Options m_options;
    std::vector<Item> m_items;
    int m_rows = 0;
    int m_columns = 0;
    std::uint64_t m_revision = ~std::uint64_t{0};
    std::string m_optionsKey;

    Place m_anchor;
    Place m_caret;
    bool m_selecting = false;

    std::string m_query;
    std::vector<Match> m_matches;
    std::size_t m_current = 0;
    bool m_showMatch = false;

    bool m_follow = true;
    float m_lastScroll = 0;
};

} // namespace b2op::ui
