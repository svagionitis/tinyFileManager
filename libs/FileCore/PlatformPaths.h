/// @file PlatformPaths.h
/// @brief Cross-platform user config and cache directory resolution (Linux XDG / Windows APPDATA).
#pragma once

#include <string>

namespace tfm::file {

/// @class PlatformPaths
/// @brief Resolves OS-standard application directories for tinyFileManager.
class PlatformPaths final {
public:
    /// @brief Return the platform-specific config directory for tinyFileManager.
    /// @details Resolves $XDG_CONFIG_HOME/tfm (or $HOME/.config/tfm) on Linux and
    ///          %APPDATA%/tfm on Windows.
    /// @return UTF-8 normalized POSIX-separator path (may be empty if env is unset).
    [[nodiscard]] static std::string configDir();

    /// @brief Return the platform-specific cache directory for tinyFileManager.
    /// @details Resolves $XDG_CACHE_HOME/tfm (or $HOME/.cache/tfm) on Linux and
    ///          %LOCALAPPDATA%/tfm on Windows.
    /// @return UTF-8 normalized POSIX-separator path (may be empty if env is unset).
    [[nodiscard]] static std::string cacheDir();

    /// @brief Return the platform-specific log directory for tinyFileManager.
    /// @details Resolves $XDG_STATE_HOME/tfm/logs (or $HOME/.local/state/tfm/logs) on Linux
    ///          and %LOCALAPPDATA%/tfm/logs on Windows.
    /// @return UTF-8 normalized POSIX-separator path (may be empty if env is unset).
    [[nodiscard]] static std::string logDir();
};

} // namespace tfm::file
