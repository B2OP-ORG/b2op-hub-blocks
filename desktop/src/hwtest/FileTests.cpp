#include "TestList.h"

#include "device/ErrorKeys.h"

#include <algorithm>
#include <atomic>
#include <thread>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::asBytes;
using device::asText;

namespace
{

/// A copy, because a test must not write where another one has left something.
std::string newFolder(Context& t, std::string_view name)
{
    const std::string folder = t.path(name);
    t.need(t.hub().makeFolder(folder));
    return folder;
}

std::vector<std::string> names(Context& t, const std::string& folder)
{
    std::vector<std::string> result;
    for (const device::DirEntry& entry : t.need(t.hub().listFolder(folder)))
        result.push_back(entry.name + (entry.isFolder ? "/" : ""));
    std::ranges::sort(result);
    return result;
}

std::string read(Context& t, const std::string& path)
{
    return std::string(asText(t.need(t.hub().readFile(path, t.stop()))));
}

/// Every possible byte, also the one that begins a frame.
std::string bytes(std::size_t size)
{
    std::string content;
    content.reserve(size);
    for (std::size_t i = 0; i < size; ++i)
        content += static_cast<char>(i % 3 == 0 ? 0x7E : (i * 31 + i / 256) & 0xFF);
    return content;
}

std::string speed(std::size_t size, Clock::time_point start)
{
    return fmt::format("{:.1f} kB/s",
                       static_cast<double>(size) / 1000 / std::chrono::duration<double>(Clock::now() - start).count());
}

std::string folders(Context& t)
{
    const std::string deep = t.path("folders/one/two");
    t.need(t.hub().makeFolder(deep));
    t.need(t.hub().makeFolder(deep)); // no error if it is there
    t.need(t.hub().writeFile(deep + "/file.txt", asBytes("x")));
    t.check(names(t, t.path("folders/one")) == std::vector<std::string>{"two/"}, "the folder has something else");
    t.check(names(t, deep) == std::vector<std::string>{"file.txt"}, "the file is missing");
    t.refused(t.hub().makeFolder(deep + "/file.txt/three"), "a folder inside a file", "not a directory");
    t.refused(t.hub().remove(deep), "removing a folder that is not empty");
    t.need(t.hub().remove(deep + "/file.txt"));
    t.need(t.hub().remove(deep));
    t.check(names(t, t.path("folders/one")).empty(), "the folder is still there");
    t.refused(t.hub().remove(deep), "removing a missing folder");
    return {};
}

/// Around the sizes of frames, pieces and reports.
std::string sizes(Context& t)
{
    const std::string file = newFolder(t, "sizes") + "/file.bin";
    for (const std::size_t size : {0, 1, 511, 512, 513, 1023, 1024, 1025, 4096, 4097, 9000})
    {
        const std::string content = bytes(size);
        t.need(t.hub().writeFile(file, asBytes(content), t.stop()));
        const std::string back = read(t, file);
        t.check(back == content, "{} bytes came back differently ({} bytes)", size, back.size());
    }
    return {};
}

std::string upload(Context& t)
{
    t.bigContent.clear();
    std::string content;
    for (int i = 0; content.size() < 100'000; ++i)
        content += fmt::format("line {} Árvíztűrő\n", i);
    const auto start = Clock::now();
    std::size_t last = 0;
    bool backwards = false;
    t.need(t.hub().writeFile(t.path("big.txt"), asBytes(content), t.stop(), [&](std::size_t done, std::size_t) {
        backwards = backwards || done < last;
        last = done;
    }));
    const std::string result = speed(content.size(), start);
    t.check(!backwards && last == content.size(), "the progress ends at {} of {}", last, content.size());
    t.bigContent = std::move(content);
    return result;
}

std::string download(Context& t)
{
    if (t.bigContent.empty())
        Context::skip("testBefore");
    const auto start = Clock::now();
    const std::string back = read(t, t.path("big.txt"));
    const std::string result = speed(back.size(), start);
    const auto [there, here] = std::ranges::mismatch(back, t.bigContent);
    t.check(back == t.bigContent, "{} of {} bytes, different from byte {}", back.size(), t.bigContent.size(),
            there - back.begin());
    return result;
}

std::string copy(Context& t)
{
    const std::string folder = newFolder(t, "copy");
    const std::string content = bytes(20'000);
    t.need(t.hub().writeFile(folder + "/a", asBytes(content), t.stop()));
    const auto start = Clock::now();
    t.need(t.hub().copy(folder + "/a", folder + "/b", t.stop()));
    const std::string result = speed(content.size(), start);
    t.check(read(t, folder + "/b") == content, "the copy is different");
    t.check(names(t, folder) == std::vector<std::string>{"a", "b"}, "the original has gone");
    t.refused(t.hub().copy(folder + "/missing", folder + "/c"), "copying a missing file");
    return result;
}

std::string move(Context& t)
{
    const std::string folder = newFolder(t, "move");
    t.need(t.hub().makeFolder(folder + "/inside"));
    t.need(t.hub().writeFile(folder + "/a", asBytes("content")));
    t.need(t.hub().move(folder + "/a", folder + "/b"));
    t.need(t.hub().move(folder + "/b", folder + "/inside/c"));
    t.check(names(t, folder) == std::vector<std::string>{"inside/"}, "the file is still there");
    t.check(read(t, folder + "/inside/c") == "content", "the content has changed");
    t.need(t.hub().move(folder + "/inside", folder + "/renamed"));
    t.check(read(t, folder + "/renamed/c") == "content", "the folder was not renamed");
    t.refused(t.hub().move(folder + "/missing", folder + "/d"), "moving a missing file");
    return {};
}

std::string overwrite(Context& t)
{
    const std::string file = newFolder(t, "overwrite") + "/file.txt";
    t.need(t.hub().writeFile(file, asBytes(std::string(5000, 'a')), t.stop()));
    t.need(t.hub().writeFile(file, asBytes("short")));
    const std::string back = read(t, file);
    t.check(back == "short", "{} bytes instead of 5", back.size());
    return {};
}

std::string unicode(Context& t)
{
    const std::string folder = newFolder(t, "árvíz tűrő");
    const std::string name = "tükörfúrógép 🤖.txt";
    t.need(t.hub().writeFile(folder + "/" + name, asBytes("ő")));
    const std::vector<std::string> there = names(t, folder);
    t.check(there == std::vector<std::string>{name}, "the name is now \"{}\"", there.empty() ? "" : there[0]);
    t.check(read(t, folder + "/" + name) == "ő", "the content has changed");
    return {};
}

/// More names than fit into one answer.
std::string many(Context& t)
{
    const bool paged = t.hub().supports(device::Capability::PagedLs);
    const std::size_t count = paged ? 100 : 40;
    const std::string folder = newFolder(t, "many");
    const auto name = [&](std::size_t i) { return fmt::format("a file with a long name {:03}.txt", i); };
    const auto start = Clock::now();
    if (t.isSimulated())
    {
        for (std::size_t i = 0; i < count; ++i)
            t.need(t.hub().writeFile(folder + "/" + name(i), asBytes("x")));
    }
    else
    {
        t.python(fmt::format("for i in range({}):\n"
                             " with open('{}/a file with a long name %03d.txt'%i,'w') as f: f.write('x')\n",
                             count, folder),
                 60s);
    }
    const double milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    const auto listing = Clock::now();
    const std::vector<std::string> there = names(t, folder);
    const double took = std::chrono::duration<double, std::milli>(Clock::now() - listing).count();
    t.check(there.size() == count, "{} of {} files are in the list", there.size(), count);
    for (std::size_t i = 0; i < count; ++i)
        t.check(there[i] == name(i), "\"{}\" instead of \"{}\"", there[i], name(i));
    return fmt::format("{:.0f} ms for a new file, {:.0f} ms for the list of {}",
                       milliseconds / static_cast<double>(count), took, count);
}

std::string cancel(Context& t)
{
    const std::string folder = newFolder(t, "cancel");
    const std::string content = bytes(60'000);
    std::stop_source stop;
    const base::Result<> uploaded = t.hub().writeFile(folder + "/cancelled", asBytes(content), stop.get_token(),
                                                      [&](std::size_t done, std::size_t) {
                                                          if (done > 8'000)
                                                              stop.request_stop();
                                                      });
    t.check(!uploaded && device::errors::isCancelled(uploaded.error()), "the upload was not cancelled");
    t.check(names(t, folder).empty(), "a part of the file is still there");

    t.need(t.hub().writeFile(folder + "/file", asBytes(content), t.stop()));
    std::stop_source again;
    const base::Result<device::Bytes> downloaded =
        t.hub().readFile(folder + "/file", again.get_token(), [&](std::size_t done, std::size_t) {
            if (done > 8'000)
                again.request_stop();
        });
    t.check(!downloaded && device::errors::isCancelled(downloaded.error()), "the download was not cancelled");
    // The link works, and the hub is not busy any more.
    t.need(t.hub().ping());
    t.need(t.hub().writeFile(folder + "/next", asBytes("x")));
    t.check(read(t, folder + "/next") == "x", "the next file is wrong");
    return {};
}

/// Short requests do not wait for a transfer.
std::string meanwhile(Context& t)
{
    const std::string folder = newFolder(t, "meanwhile");
    const std::string content = bytes(40'000);
    std::atomic<bool> finished = false;
    base::Result<> uploaded;
    int pings = 0;
    double longest = 0;
    bool answered = true;
    {
        const std::jthread transfer([&] {
            uploaded = t.hub().writeFile(folder + "/file", asBytes(content), t.stop());
            finished = true;
        });
        while (!finished)
        {
            const auto start = Clock::now();
            answered = t.hub().ping() && t.hub().listFolder(folder) && answered;
            longest = std::max(longest, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            ++pings;
            std::this_thread::sleep_for(50ms);
        }
    }
    t.need(uploaded);
    t.check(answered, "a request failed during the transfer");
    t.check(read(t, folder + "/file") == content, "the file is damaged");
    return fmt::format("{} requests, at most {:.0f} ms", pings, longest);
}

/// Only with items of its own: the user's stay where they are.
std::string trash(Context& t)
{
    if (!t.hub().supports(device::Kind::Trash))
        Context::skip("oldFirmware");
    const std::string folder = newFolder(t, "trash");
    const std::string content = bytes(5'000);
    t.need(t.hub().makeFolder(folder + "/deep/empty"));
    t.need(t.hub().writeFile(folder + "/deep/a.bin", asBytes(content), t.stop()));
    t.need(t.hub().writeFile(folder + "/b.txt", asBytes("b")));

    const auto listed = [&](const std::string& id) {
        const std::vector<device::TrashItem> items = t.need(t.hub().listTrash());
        const auto item = std::ranges::find(items, id, &device::TrashItem::id);
        return item == items.end() ? std::nullopt : std::optional(*item);
    };
    const auto start = Clock::now();
    const std::string deep = t.need(t.hub().moveToTrash(folder + "/deep", t.stop()));
    const auto time = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    t.check(names(t, folder) == std::vector<std::string>{"b.txt"}, "the folder is still there");
    const std::optional<device::TrashItem> item = listed(deep);
    t.check(item && item->isFolder && item->path == folder + "/deep" && item->size == content.size(),
            "the item is missing, or its description is wrong");
    t.check(t.need(t.hub().restoreFromTrash(deep, {}, t.stop())) == folder + "/deep", "it came back elsewhere");
    t.check(read(t, folder + "/deep/a.bin") == content, "the content is different");
    t.check(names(t, folder + "/deep") == std::vector<std::string>{"a.bin", "empty/"}, "something is missing");
    t.check(!listed(deep), "the item is still in the trash");

    // Never over something else.
    const std::string file = t.need(t.hub().moveToTrash(folder + "/b.txt", t.stop()));
    t.need(t.hub().writeFile(folder + "/b.txt", asBytes("new")));
    t.refused(t.hub().restoreFromTrash(file), "restoring over a file", "EEXIST");
    t.need(t.hub().restoreFromTrash(file, folder + "/new/c.txt", t.stop()));
    t.check(read(t, folder + "/b.txt") == "new" && read(t, folder + "/new/c.txt") == "b", "the files got mixed up");

    const std::string last = t.need(t.hub().moveToTrash(folder + "/b.txt", t.stop()));
    t.need(t.hub().deleteFromTrash(last));
    t.refused(t.hub().restoreFromTrash(last), "restoring what is deleted for good", "ENOENT");
    t.refused(t.hub().moveToTrash(folder + "/missing"), "deleting a missing file", "ENOENT");
    return fmt::format("{:.0f} ms", time);
}

/// On the card, changing a file that is open would damage others.
std::string inUse(Context& t)
{
    if (!t.hub().supports(device::Kind::Trash))
        Context::skip("oldFirmware");
    const std::string folder = newFolder(t, "in-use");
    if (!folder.starts_with("/sd/"))
        Context::skip("noPart");
    const std::string file = folder + "/log.txt";
    t.need(t.hub().writeFile(file, asBytes("first")));
    // Kept in a module: a file that nobody has any more would be closed.
    t.python(fmt::format("import sys\nf = open('{}', 'a')\nf.write(' second')\nsys.modules['hwfile'] = f", file));
    // Closed whatever happens, or nobody can tidy up.
    const base::Result<> removed = t.hub().remove(file);
    const base::Result<> moved = t.hub().move(file, folder + "/b.txt");
    const base::Result<std::string> trashed = t.hub().moveToTrash(folder);
    t.python("import sys\nsys.modules.pop('hwfile').close()");
    t.refused(removed, "deleting an open file", "EBUSY");
    t.refused(moved, "renaming an open file", "EBUSY");
    t.refused(trashed, "deleting a folder with an open file", "EBUSY");
    t.check(read(t, file) == "first second", "the file is damaged");
    t.need(t.hub().remove(file));
    return {};
}

constexpr Test kTests[] = {
    {"files", "folders", folders},
    {"files", "sizes", sizes},
    {"files", "upload", upload},
    {"files", "download", download, {.after = "upload"}},
    {"files", "copy", copy},
    {"files", "move", move},
    {"files", "overwrite", overwrite},
    {"files", "unicode", unicode},
    {"files", "cancel", cancel},
    {"files", "meanwhile", meanwhile},
    {"files", "many", many},
    {"files", "trash", trash},
    {"files", "inUse", inUse, {.python = true}},
};

} // namespace

std::span<const Test> fileTests()
{
    return kTests;
}

} // namespace b2op::hwtest
