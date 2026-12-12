#include "run/FirmwareFiles.h"

#include "FirmwareFilesData.h"

#include <nlohmann/json.hpp>

namespace b2op::run
{

const std::set<std::string, std::less<>>& firmwareFiles()
{
    static const std::set<std::string, std::less<>> files = [] {
        std::set<std::string, std::less<>> result;
        const nlohmann::json data = nlohmann::json::parse(kFirmwareFilesJson);
        for (const nlohmann::json& file : data.at("files"))
            result.insert(file.get<std::string>());
        return result;
    }();
    return files;
}

const std::set<std::string, std::less<>>& firmwareFolders()
{
    static const std::set<std::string, std::less<>> folders = [] {
        std::set<std::string, std::less<>> result;
        for (const std::string& file : firmwareFiles())
        {
            for (std::size_t slash = file.find('/', 1); slash != std::string::npos; slash = file.find('/', slash + 1))
                result.insert(file.substr(0, slash));
        }
        return result;
    }();
    return folders;
}

bool isFirmwareFile(std::string_view path)
{
    return firmwareFiles().contains(path);
}

bool holdsFirmwareFiles(std::string_view folder)
{
    return firmwareFolders().contains(folder);
}

} // namespace b2op::run
