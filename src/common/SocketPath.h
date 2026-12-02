// Socket path resolution shared by the engine and delta-engine-ctl (std only).
#pragma once
#include <cstdlib>
#include <string>

namespace delta
{

inline std::string defaultSocketPath()
{
    if (const char* env = std::getenv("DELTA_ENGINE_SOCKET"); env != nullptr && *env != '\0')
        return env;

#if defined(__APPLE__)
    const char* home = std::getenv("HOME");
    return std::string(home != nullptr ? home : "") + "/Library/Application Support/DELTA/engine/engine.sock";
#else
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg != nullptr && *xdg != '\0')
        return std::string(xdg) + "/delta-engine.sock";
    return "/tmp/delta-engine.sock";
#endif
}

} // namespace delta
