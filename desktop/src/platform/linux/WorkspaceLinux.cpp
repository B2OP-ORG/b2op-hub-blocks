#include "WorkspacePlatform.h"

#include "base/Environment.h"

#include <fmt/format.h>

#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace b2op::project::detail
{

namespace fs = std::filesystem;

namespace
{

std::string systemError()
{
    return std::strerror(errno);
}

/// Percent-encoding of a path for the Path= line, as the specification wants it.
std::string encodePath(const std::string& path)
{
    std::string encoded;
    for (const char c : path)
    {
        const auto byte = static_cast<unsigned char>(c);
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') ||
            c == '/' || c == '-' || c == '_' || c == '.' || c == '~')
            encoded += c;
        else
            encoded += fmt::format("%{:02X}", byte);
    }
    return encoded;
}

/// The top of the file system that `path` is on.
fs::path mountPoint(const fs::path& path, dev_t device)
{
    fs::path current = path;
    while (current.has_parent_path() && current.parent_path() != current)
    {
        struct stat info{};
        if (lstat(current.parent_path().c_str(), &info) != 0 || info.st_dev != device)
            break;
        current = current.parent_path();
    }
    return current;
}

bool usable(const fs::path& trash)
{
    std::error_code error;
    fs::create_directories(trash / "files", error);
    fs::create_directories(trash / "info", error);
    return !error && access((trash / "files").c_str(), W_OK) == 0 && access((trash / "info").c_str(), W_OK) == 0;
}

/// The trash for files on `device`: the user's own if it is there, else one at the top of
/// that file system (the specification's $topdir/.Trash/$uid or $topdir/.Trash-$uid).
std::expected<fs::path, std::string> trashFor(const fs::path& path, dev_t device)
{
    const base::Environment environment = base::Environment::current();
    const std::optional<std::string> dataHome = environment.get("XDG_DATA_HOME");
    const std::optional<std::string> home = environment.get("HOME");
    fs::path homeTrash;
    if (dataHome && !dataHome->empty())
        homeTrash = fs::path(*dataHome) / "Trash";
    else if (home && !home->empty())
        homeTrash = fs::path(*home) / ".local/share/Trash";
    if (!homeTrash.empty())
    {
        std::error_code error;
        fs::create_directories(homeTrash, error);
        struct stat info{};
        if (stat(homeTrash.c_str(), &info) == 0 && info.st_dev == device && usable(homeTrash))
            return homeTrash;
    }
    const fs::path top = mountPoint(path, device);
    const std::string uid = std::to_string(getuid());
    struct stat shared{};
    if (lstat((top / ".Trash").c_str(), &shared) == 0 && S_ISDIR(shared.st_mode) && (shared.st_mode & S_ISVTX) &&
        usable(top / ".Trash" / uid))
        return top / ".Trash" / uid;
    if (usable(top / (".Trash-" + uid)))
        return top / (".Trash-" + uid);
    return std::unexpected("no trash on the file system of " + path.string());
}

} // namespace

std::expected<TrashItem, std::string> trash(const fs::path& target)
{
    std::error_code error;
    const fs::path path = fs::absolute(target, error).lexically_normal();
    struct stat info{};
    if (lstat(path.c_str(), &info) != 0)
        return std::unexpected(systemError());
    const std::expected<fs::path, std::string> trash = trashFor(path, info.st_dev);
    if (!trash)
        return std::unexpected(trash.error());

    char date[32];
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &local);
    const std::string content =
        fmt::format("[Trash Info]\nPath={}\nDeletionDate={}\n", encodePath(path.string()), date);

    const std::string name = path.filename().string();
    for (int number = 1; number < 1000; ++number)
    {
        const std::string candidate = number == 1 ? name : fmt::format("{}.{}", name, number);
        const fs::path infoFile = *trash / "info" / (candidate + ".trashinfo");
        const int file = open(infoFile.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (file < 0)
        {
            if (errno == EEXIST)
                continue;
            return std::unexpected(systemError());
        }
        const bool written = write(file, content.data(), content.size()) == static_cast<ssize_t>(content.size());
        close(file);
        const fs::path stored = *trash / "files" / candidate;
        if (written && rename(path.c_str(), stored.c_str()) == 0)
            return TrashItem{stored, infoFile};
        const std::string reason = written ? systemError() : "cannot write " + infoFile.string();
        unlink(infoFile.c_str());
        return std::unexpected(reason);
    }
    return std::unexpected("too many files of that name in the trash");
}

namespace
{

class LinuxLock final : public ProjectLock
{
  public:
    explicit LinuxLock(int file) : m_file(file) {}
    ~LinuxLock() override { close(m_file); }

  private:
    int m_file;
};

} // namespace

std::unique_ptr<ProjectLock> lockFile(const fs::path& path, const std::string& key)
{
    const int file = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (file < 0)
        return std::make_unique<LinuxLock>(-1); // no lock files possible: do without
    if (flock(file, LOCK_EX | LOCK_NB) != 0)
    {
        close(file);
        return nullptr;
    }
    if (ftruncate(file, 0) == 0)
    {
        const std::string text = fmt::format("{}\n{}\n", getpid(), key);
        [[maybe_unused]] const ssize_t written = write(file, text.data(), text.size());
    }
    return std::make_unique<LinuxLock>(file);
}

} // namespace b2op::project::detail
