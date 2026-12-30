#pragma once

// Translation keys of the errors this module reports. Every key here needs an entry in the
// translation catalogs.
namespace b2op::base::errors
{

inline constexpr const char* kFileRead = "desktop.errors.fileRead";               // {{file}}
inline constexpr const char* kFileWrite = "desktop.errors.fileWrite";             // {{file}}
inline constexpr const char* kInvalidJson = "desktop.errors.invalidJson";         //
inline constexpr const char* kDirectories = "desktop.errors.directories";         //
inline constexpr const char* kProgramNotFound = "desktop.errors.programNotFound"; // {{program}}
inline constexpr const char* kProgramStart = "desktop.errors.programStart";       // {{program}}
inline constexpr const char* kProgramTimeout = "desktop.errors.programTimeout";   // {{program}}
inline constexpr const char* kToolNotFound = "desktop.errors.toolNotFound";       // {{tool}}
inline constexpr const char* kToolBroken = "desktop.errors.toolBroken";           // {{tool}}
inline constexpr const char* kToolTooOld = "desktop.errors.toolTooOld";           // {{tool}} {{version}} {{needed}}
inline constexpr const char* kToolTooNew = "desktop.errors.toolTooNew";           // {{tool}} {{version}} {{needed}}
inline constexpr const char* kDownload = "desktop.errors.download";               // {{url}} {{error}}
inline constexpr const char* kDownloadStatus = "desktop.errors.downloadStatus";   // {{url}} {{status}}
inline constexpr const char* kDownloadCancelled = "desktop.errors.downloadCancelled"; //
inline constexpr const char* kNotHttps = "desktop.errors.notHttps";               // {{url}}
inline constexpr const char* kToolStorePlaceholder = "desktop.errors.toolStorePlaceholder"; // {{tool}}

} // namespace b2op::base::errors
