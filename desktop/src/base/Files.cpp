#include "base/Files.h"

#include "AtomicFile.h"
#include "base/ErrorKeys.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <atomic>
#include <cerrno>
#include <memory>
#include <system_error>

namespace b2op::base
{

namespace
{

struct CloseFile
{
    void operator()(std::FILE* file) const { std::fclose(file); }
};

std::unexpected<Error> fileError(const char* key, const std::filesystem::path& file, const std::string& reason)
{
    const std::string name = pathToUtf8(file);
    return fail(key, fmt::format("{}: {}", name, reason), {{"file", name}});
}

std::string lastError()
{
    return std::generic_category().message(errno);
}

} // namespace

Result<std::string> readFile(const std::filesystem::path& file)
{
    std::error_code error;
    if (std::filesystem::is_directory(file, error))
        return fileError(errors::kFileRead, file, "is a directory");
    const std::unique_ptr<std::FILE, CloseFile> input(detail::openFile(file, "rb"));
    if (!input)
        return fileError(errors::kFileRead, file, lastError());

    std::string content;
    char buffer[64 * 1024];
    while (const std::size_t size = std::fread(buffer, 1, sizeof buffer, input.get()))
        content.append(buffer, size);
    if (std::ferror(input.get()))
        return fileError(errors::kFileRead, file, lastError());
    return content;
}

Result<> writeFile(const std::filesystem::path& file, std::string_view content)
{
    std::error_code error;
    std::filesystem::path target = file;
    if (std::filesystem::is_symlink(target, error))
        target = std::filesystem::weakly_canonical(target, error);
    if (error && error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory)
        return fileError(errors::kFileWrite, file, error.message());
    if (target.has_parent_path())
    {
        std::filesystem::create_directories(target.parent_path(), error);
        if (error)
            return fileError(errors::kFileWrite, file, error.message());
    }

    // Hidden, so that a file left behind by a crash is not taken for a project file.
    static std::atomic<unsigned> counter = 0;
    std::filesystem::path temporary = target.parent_path() / pathFromUtf8(fmt::format(
        ".{}.{}-{}.tmp", pathToUtf8(target.filename()), detail::currentProcessId(), counter++));

    const auto abandon = [&](const std::string& reason) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return fileError(errors::kFileWrite, file, reason);
    };

    std::unique_ptr<std::FILE, CloseFile> output(detail::openFile(temporary, "wb"));
    if (!output)
        return fileError(errors::kFileWrite, file, lastError());
    if (std::fwrite(content.data(), 1, content.size(), output.get()) != content.size() ||
        !detail::syncFile(output.get()))
    {
        const std::string reason = lastError();
        output.reset();
        return abandon(reason);
    }
    if (std::fclose(output.release()) != 0)
        return abandon(lastError());

    detail::copyPermissions(target, temporary);
    std::filesystem::rename(temporary, target, error);
    if (error)
        return abandon(error.message());
    return {};
}

} // namespace b2op::base
