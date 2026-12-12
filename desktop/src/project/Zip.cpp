#include "project/Zip.h"

#include "project/ErrorKeys.h"

#include <miniz.h>

#include <set>

namespace b2op::project
{

base::Result<std::string> projectToZip(const Project& project, const std::map<std::string, std::string>& originals)
{
    const Exported exported = projectToEntries(project, originals, {.withId = false});
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 64 * 1024))
        return base::fail(errors::kZipWrite, "mz_zip_writer_init_heap", {{"file", project.title}});
    bool ok = true;
    for (const auto& [path, bytes] : exported.files)
        ok = ok && mz_zip_writer_add_mem(&zip, path.c_str(), bytes.data(), bytes.size(), 6);
    for (const std::string& folder : exported.emptyFolders)
        ok = ok && mz_zip_writer_add_mem(&zip, (folder + "/").c_str(), nullptr, 0, 0);
    void* buffer = nullptr;
    std::size_t size = 0;
    ok = ok && mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size);
    std::string result;
    if (ok)
        result.assign(static_cast<const char*>(buffer), size);
    mz_free(buffer); // ours after finalizing
    const mz_zip_error error = mz_zip_get_last_error(&zip);
    mz_zip_writer_end(&zip);
    if (!ok)
        return base::fail(errors::kZipWrite, mz_zip_get_error_string(error), {{"file", project.title}});
    return result;
}

base::Result<Imported> zipToProject(std::string_view bytes, const std::string& fallbackTitle)
{
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0))
        return base::fail(errors::kZipRead, mz_zip_get_error_string(mz_zip_get_last_error(&zip)),
                          {{"file", fallbackTitle}});
    std::map<std::string, std::string> files;
    bool ok = true;
    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < count && ok; ++i)
    {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat))
        {
            ok = false;
            break;
        }
        const std::string name = stat.m_filename;
        if (name.starts_with("__MACOSX/") || name == ".DS_Store" || name.ends_with("/.DS_Store"))
            continue;
        if (stat.m_is_directory)
        {
            files[name.ends_with('/') ? name : name + "/"] = {};
            continue;
        }
        std::size_t size = 0;
        void* data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
        if (!data)
        {
            ok = false;
            break;
        }
        files[name].assign(static_cast<const char*>(data), size);
        mz_free(data);
    }
    const mz_zip_error error = mz_zip_get_last_error(&zip);
    mz_zip_reader_end(&zip);
    if (!ok)
        return base::fail(errors::kZipRead, mz_zip_get_error_string(error), {{"file", fallbackTitle}});

    // "proj/main.py", "proj/lib/x.py" → "main.py", "lib/x.py"
    std::string title = fallbackTitle;
    std::set<std::string> tops;
    bool allNested = true;
    for (const auto& [name, content] : files)
    {
        tops.insert(name.substr(0, name.find('/')));
        allNested = allNested && name.find('/') != std::string::npos;
    }
    std::string prefix;
    if (tops.size() == 1 && allNested)
    {
        prefix = *tops.begin() + "/";
        if (title.empty())
            title = *tops.begin();
    }
    Entries entries;
    for (auto& [name, content] : files)
    {
        if (name.size() <= prefix.size())
            continue;
        std::string path = name.substr(prefix.size());
        if (path.ends_with('/'))
            entries.folders.push_back(path.substr(0, path.size() - 1));
        else
            entries.files[std::move(path)] = std::move(content);
    }
    return projectFromEntries(entries, title);
}

} // namespace b2op::project
