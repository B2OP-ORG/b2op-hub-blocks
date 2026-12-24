#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace b2op::ui
{

/// What a visual editor keeps for all its tabs: the arrangement of its parts, which widgets are
/// hidden or locked in the editor (never in the file), and the undo history of each file. The
/// scene editor and the remote controller editor each have one.
class SceneEditorState
{
  public:
    struct Layout;
    /// Kept in `file` (JSON), except the histories, which last while the program runs. Without
    /// `parts`, those of the scene editor.
    explicit SceneEditorState(std::filesystem::path file);
    SceneEditorState(std::filesystem::path file, std::vector<std::string> parts, Layout defaults);

    // ── Arrangement ──────────────────────────────────────────────────────────────────────

    /// Parts of the editor, by id: "outline", "properties", "palette" for scenes.
    const std::vector<std::string>& parts() const { return m_parts; }
    static const std::vector<std::string>& sceneParts();
    struct Column
    {
        /// Groups from the top; each a stack of tabs.
        std::vector<std::vector<std::string>> groups;
        /// Height share of each group.
        std::vector<float> shares;
        /// Width without display scaling.
        float width = 240;
        bool operator==(const Column&) const = default;
    };
    struct Layout
    {
        Column left;
        Column right;
        std::set<std::string> closed;
        bool operator==(const Layout&) const = default;
    };
    /// The scene editor's.
    static Layout defaultLayout();
    const Layout& layout() const { return m_layout; }
    /// Changes each time the arrangement does: editors with an older one build theirs again.
    unsigned layoutVersion() const { return m_layoutVersion; }
    void setLayout(Layout layout);
    bool isOpen(const std::string& part) const { return !m_layout.closed.contains(part); }
    void setOpen(const std::string& part, bool open);

    // ── Hidden and locked in the editor ──────────────────────────────────────────────────

    /// `file` is the project folder and the file's path, see key().
    const std::set<std::string>& hidden(const std::string& file) const;
    const std::set<std::string>& locked(const std::string& file) const;
    void setHidden(const std::string& file, const std::string& uid, bool hidden);
    void setLocked(const std::string& file, const std::string& uid, bool locked);
    static std::string key(const std::filesystem::path& folder, const std::string& path);

    // ── Undo ─────────────────────────────────────────────────────────────────────────────

    struct Snapshot
    {
        std::string content;
        std::set<std::string> selection;
    };
    /// One per file, as the web app's editHistory.ts: whole contents with the selection.
    class History
    {
      public:
        /// Records an edit; `before` is what it replaces. Edits with the same `coalesce` key
        /// within a second are one step (nudges, a colour being picked).
        void record(Snapshot before, const std::optional<std::string>& coalesce = std::nullopt);
        std::optional<Snapshot> undo(Snapshot current);
        std::optional<Snapshot> redo(Snapshot current);
        bool canUndo() const { return !m_past.empty(); }
        bool canRedo() const { return !m_future.empty(); }

      private:
        std::vector<Snapshot> m_past;
        std::vector<Snapshot> m_future;
        std::optional<std::string> m_lastKey;
        std::chrono::steady_clock::time_point m_lastAt;
    };
    History& history(const std::string& file) { return m_histories[file]; }

  private:
    void load();
    void save() const;

    std::filesystem::path m_file;
    std::vector<std::string> m_parts;
    Layout m_defaults;
    Layout m_layout;
    unsigned m_layoutVersion = 1;
    std::map<std::string, std::set<std::string>> m_hidden;
    std::map<std::string, std::set<std::string>> m_locked;
    std::map<std::string, History> m_histories;
};

} // namespace b2op::ui
