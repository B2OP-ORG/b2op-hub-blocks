#pragma once

#include <compare>
#include <optional>
#include <string>
#include <string_view>

namespace b2op::base
{

/// Version number such as "2.10.0" or "2.10.0-beta.1".
struct Version
{
    int major = 0;
    int minor = 0;
    int patch = 0;
    /// Text after the "-", empty for a release.
    std::string preRelease;

    /// The whole text must be a version: one to three numbers, optionally "-suffix".
    static std::optional<Version> parse(std::string_view text);
    /// First version with at least major.minor in program output, e.g. "esptool.py v4.7.0".
    static std::optional<Version> find(std::string_view text);

    std::string toString() const;

    /// Same order as compareVersions() in the web app (src/version/versions.ts): numbers are
    /// compared as numbers, and a pre-release comes before its release.
    friend std::strong_ordering operator<=>(const Version& a, const Version& b);
    friend bool operator==(const Version& a, const Version& b) = default;
};

} // namespace b2op::base
