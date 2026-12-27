#pragma once

#include <filesystem>
#include <set>
#include <string>

// Which projects may run live without asking first. A live program has the user's full rights
// on this computer (there is no sandbox), so code that came from elsewhere runs only after the
// user said yes once. Projects made here (New project, or a copy of a trusted one) need no
// question. Kept by folder in the app's state.
namespace b2op::live
{

class TrustStore
{
  public:
    explicit TrustStore(std::filesystem::path file);

    bool isTrusted(const std::filesystem::path& folder) const;
    void trust(const std::filesystem::path& folder);
    /// Asks again next time: its contents came from elsewhere (an import, a hub).
    void forget(const std::filesystem::path& folder);
    /// The folder was renamed or moved.
    void moved(const std::filesystem::path& from, const std::filesystem::path& to);
    /// A copy: trusted when the original is.
    void copied(const std::filesystem::path& from, const std::filesystem::path& to);

  private:
    static std::string keyOf(const std::filesystem::path& folder);
    void save() const;

    std::filesystem::path m_file;
    std::set<std::string> m_trusted;
};

} // namespace b2op::live
