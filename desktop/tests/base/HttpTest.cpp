// Downloads: local files, addresses, refusals; with B2OP_NETWORK=1 also real servers (a valid
// certificate, a bad one, cancelling).

#include "base/Http.h"

#include "TestSupport.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"

#include <doctest/doctest.h>

#include <cstdlib>

using namespace b2op::base;
namespace fs = std::filesystem;

TEST_CASE("addresses are resolved as a browser does")
{
    CHECK(resolveUrl("https://fw.b2op.com/bin/manifest.json", "b2op_hub/v2/manifest.json") == "https://fw.b2op.com/bin/b2op_hub/v2/manifest.json");
    CHECK(resolveUrl("https://fw.b2op.com/bin/x/manifest.json", "micropython.bin") == "https://fw.b2op.com/bin/x/micropython.bin");
    CHECK(resolveUrl("https://fw.b2op.com/bin/manifest.json", "/other/a.bin") == "https://fw.b2op.com/other/a.bin");
    CHECK(resolveUrl("https://fw.b2op.com/bin/manifest.json", "https://mirror.example/a.bin") == "https://mirror.example/a.bin");
    CHECK(resolveUrl("file:///tmp/fw/manifest.json", "boot.bin") == "file:///tmp/fw/boot.bin");
}

TEST_CASE("local files through file:// addresses, also with spaces and accents")
{
    b2op::test::TemporaryDirectory dir;
    const fs::path file = dir.path() / "fő mappa" / "manifest.json";
    REQUIRE(writeFile(file, "{\"ok\":true}"));
    const std::string url = fileUrl(file);
    CHECK(url.starts_with("file://"));
    CHECK(url.find("%20") != std::string::npos);
    std::uint64_t seen = 0;
    CHECK(httpGet({.url = url}, {}, [&](std::uint64_t done, std::optional<std::uint64_t>) { seen = done; }).value() == "{\"ok\":true}");
    CHECK(seen == 11);
    REQUIRE(httpDownload({.url = url}, dir.path() / "copy" / "m.json"));
    CHECK(readFile(dir.path() / "copy" / "m.json").value() == "{\"ok\":true}");
    const Result<std::string> missing = httpGet({.url = fileUrl(dir.path() / "nothing.json")});
    REQUIRE_FALSE(missing);
    CHECK(missing.error().key == errors::kDownload);
}

TEST_CASE("only HTTPS")
{
    for (const char* url : {"http://fw.b2op.com/bin/manifest.json", "ftp://example.org/x", "fw.b2op.com"})
    {
        const Result<std::string> got = httpGet({.url = url});
        REQUIRE_FALSE(got);
        CHECK(got.error().key == errors::kNotHttps);
    }
}

TEST_CASE("real servers" * doctest::skip(std::getenv("B2OP_NETWORK") == nullptr))
{
    const Result<std::string> catalog = httpGet({.url = "https://fw.b2op.com/bin/manifest.json"});
    REQUIRE(catalog);
    CHECK(catalog->find("B2OP Hub") != std::string::npos);
    const Result<std::string> missing = httpGet({.url = "https://fw.b2op.com/bin/no-such-file.json"});
    REQUIRE_FALSE(missing);
    CHECK(missing.error().key == errors::kDownloadStatus);
    const Result<std::string> badCertificate = httpGet({.url = "https://expired.badssl.com/"});
    REQUIRE_FALSE(badCertificate);
    CHECK(badCertificate.error().key == errors::kDownload);
    std::stop_source stop;
    stop.request_stop();
    const Result<std::string> cancelled = httpGet({.url = "https://fw.b2op.com/bin/manifest.json"}, stop.get_token());
    REQUIRE_FALSE(cancelled);
    CHECK(cancelled.error().key == errors::kDownloadCancelled);
}
