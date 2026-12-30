#pragma once

// Translation keys of the errors this module reports. Every key here needs an entry in the
// translation catalogs. {{path}} is the file or folder concerned.
namespace b2op::project::errors
{

// Names
inline constexpr const char* kNameInvalid = "files.nameInvalid";
inline constexpr const char* kFolderInvalid = "files.folderInvalid";
inline constexpr const char* kExists = "files.exists";
inline constexpr const char* kNotFound = "files.notFound";
inline constexpr const char* kIntoItself = "files.intoItself";
inline constexpr const char* kNameCharacters = "desktop.project.nameCharacters";
inline constexpr const char* kNameEnd = "desktop.project.nameEnd";
inline constexpr const char* kNameReserved = "desktop.project.nameReserved";

// Folders on disk
inline constexpr const char* kTooManyFiles = "storage.errors.tooManyFiles";    // {{max}}
inline constexpr const char* kReadFolder = "desktop.project.readFolder";       // {{folder}}
inline constexpr const char* kWriteFolder = "desktop.project.writeFolder";     // {{folder}}
inline constexpr const char* kNewerVersion = "storage.errors.newerVersionNamed"; // {{title}} {{version}} {{current}} {{minor}}
inline constexpr const char* kFolderExists = "desktop.project.folderExists";   // {{folder}}
inline constexpr const char* kLocked = "desktop.project.locked";               // {{folder}}
inline constexpr const char* kTrash = "desktop.project.trash";                 // {{folder}}
inline constexpr const char* kTrashGone = "desktop.project.trashGone";         // {{folder}}
inline constexpr const char* kUndoGone = "desktop.project.undoGone";           // {{path}}
inline constexpr const char* kChangedOnDisk = "desktop.project.changedOnDisk"; // {{file}}
inline constexpr const char* kReadOnly = "desktop.project.readOnly";
inline constexpr const char* kZipRead = "desktop.project.zipRead";             // {{file}}
inline constexpr const char* kZipWrite = "desktop.project.zipWrite";           // {{file}}

} // namespace b2op::project::errors
