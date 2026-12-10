#include "base/Files.h"

#include "TestSupport.h"
#include "base/ErrorKeys.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

#include <algorithm>

using namespace b2op::base;
namespace fs = std::filesystem;

TEST_CASE("Files keep every byte, in folders with spaces and accents")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path file = directory.path() / pathFromUtf8("almappa/Ő és ű.bin");
    std::string content = "line\r\nline\n";
    content += '\0';
    content += "\xff\x1a end";
    REQUIRE(writeFile(file, content));
    CHECK(readFile(file).value() == content);

    REQUIRE(writeFile(file, "short"));
    CHECK(readFile(file).value() == "short");
    // No temporary files left behind.
    CHECK(std::distance(fs::directory_iterator(file.parent_path()), fs::directory_iterator()) == 1);
}

TEST_CASE("Reading something that is not a file")
{
    const b2op::test::TemporaryDirectory directory;
    const Result<std::string> missing = readFile(directory.path() / "missing.txt");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().key == errors::kFileRead);
    CHECK(missing.error().values.at(0).first == "file");
    CHECK_FALSE(readFile(directory.path()));
}

TEST_CASE("A failed write reports the file and keeps what is there")
{
    const b2op::test::TemporaryDirectory directory;
    REQUIRE(writeFile(directory.path() / "file", "old"));
    // A file where a folder is needed.
    const Result<> result = writeFile(directory.path() / "file" / "below", "new");
    REQUIRE_FALSE(result);
    CHECK(result.error().key == errors::kFileWrite);
    CHECK(readFile(directory.path() / "file").value() == "old");
}

#ifndef _WIN32
TEST_CASE("Writing keeps permissions and symbolic links")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path target = directory.path() / "target";
    const fs::path link = directory.path() / "link";
    REQUIRE(writeFile(target, "old"));
    fs::permissions(target, fs::perms::owner_read | fs::perms::owner_write);
    fs::create_symlink(target, link);

    REQUIRE(writeFile(link, "new"));
    CHECK(fs::is_symlink(link));
    CHECK(readFile(target).value() == "new");
    CHECK(fs::status(target).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
}
#endif
