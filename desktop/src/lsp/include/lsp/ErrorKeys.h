#pragma once

// Translation keys of the errors this module reports. Every key here needs an entry in the
// translation catalogs.
namespace b2op::lsp::errors
{

inline constexpr const char* kServerEnded = "desktop.errors.serverEnded";           // {{code}}
inline constexpr const char* kServerNotRunning = "desktop.errors.serverNotRunning"; //
inline constexpr const char* kServerBroken = "desktop.errors.serverBroken";         //
inline constexpr const char* kServerError = "desktop.errors.serverError";           //

} // namespace b2op::lsp::errors
