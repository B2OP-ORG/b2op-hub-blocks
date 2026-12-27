#include "live/Trust.h"

#include "base/Json.h"
#include "base/Log.h"
#include "base/Strings.h"

namespace b2op::live
{

TrustStore::TrustStore(std::filesystem::path file) : m_file(std::move(file))
{
    const base::Result<base::Json> read = base::readJsonFile(m_file);
    if (!read || !read->is_object() || !read->contains("trusted") || !(*read)["trusted"].is_array())
        return;
    for (const base::Json& folder : (*read)["trusted"])
        if (folder.is_string())
            m_trusted.insert(folder.get<std::string>());
}

std::string TrustStore::keyOf(const std::filesystem::path& folder)
{
    std::string key = base::pathToUtf8(folder.lexically_normal());
    while (key.size() > 1 && (key.back() == '/' || key.back() == '\\'))
        key.pop_back();
    return key;
}

bool TrustStore::isTrusted(const std::filesystem::path& folder) const
{
    return m_trusted.contains(keyOf(folder));
}

void TrustStore::trust(const std::filesystem::path& folder)
{
    if (m_trusted.insert(keyOf(folder)).second)
        save();
}

void TrustStore::forget(const std::filesystem::path& folder)
{
    if (m_trusted.erase(keyOf(folder)) > 0)
        save();
}

void TrustStore::moved(const std::filesystem::path& from, const std::filesystem::path& to)
{
    const bool trusted = m_trusted.erase(keyOf(from)) > 0;
    // Whatever was at the new place before is gone.
    m_trusted.erase(keyOf(to));
    if (trusted)
        m_trusted.insert(keyOf(to));
    save();
}

void TrustStore::copied(const std::filesystem::path& from, const std::filesystem::path& to)
{
    if (isTrusted(from))
        trust(to);
    else
        forget(to);
}

void TrustStore::save() const
{
    base::Json list = base::Json::array();
    for (const std::string& folder : m_trusted)
        list.push_back(folder);
    if (const base::Result<> written = base::writeJsonFile(m_file, {{"trusted", list}}); !written)
        base::log::warning("live mode: trust not saved: {}", written.error().detail);
}

} // namespace b2op::live
