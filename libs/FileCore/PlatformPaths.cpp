/// @file PlatformPaths.cpp
/// @brief Implementation of cross-platform config and cache directory resolution.
#include "PlatformPaths.h"

#include <cstddef>
#include <cstdlib>

#include <string>

namespace tfm::file {

namespace {

std::string getEnvVar(const char* name) {
#if defined(_WIN32)
    char* raw{nullptr};
    std::size_t len{0U};
    if (_dupenv_s(&raw, &len, name) != 0 || raw == nullptr) {
        return std::string{};
    }
    std::string val{raw};
    std::free(raw);
    return val;
#else
    const char* const raw{std::getenv(name)};
    return (raw != nullptr) ? std::string{raw} : std::string{};
#endif
}

std::string normalizeSeps(std::string path) {
    for (char& ch : path) {
        if (ch == '\\') {
            ch = '/';
        }
    }
    while (path.size() > 1U && path.back() == '/') {
        path.pop_back();
    }
    return path;
}

} // namespace

std::string PlatformPaths::configDir() {
#if defined(_WIN32)
    const std::string appData{getEnvVar("APPDATA")};
    if (!appData.empty()) {
        return normalizeSeps(appData) + "/tfm";
    }
    return std::string{};
#else
    const std::string xdg{getEnvVar("XDG_CONFIG_HOME")};
    if (!xdg.empty()) {
        return normalizeSeps(xdg) + "/tfm";
    }
    const std::string home{getEnvVar("HOME")};
    if (!home.empty()) {
        return normalizeSeps(home) + "/.config/tfm";
    }
    return std::string{};
#endif
}

std::string PlatformPaths::cacheDir() {
#if defined(_WIN32)
    const std::string localAppData{getEnvVar("LOCALAPPDATA")};
    if (!localAppData.empty()) {
        return normalizeSeps(localAppData) + "/tfm";
    }
    return std::string{};
#else
    const std::string xdg{getEnvVar("XDG_CACHE_HOME")};
    if (!xdg.empty()) {
        return normalizeSeps(xdg) + "/tfm";
    }
    const std::string home{getEnvVar("HOME")};
    if (!home.empty()) {
        return normalizeSeps(home) + "/.cache/tfm";
    }
    return std::string{};
#endif
}

std::string PlatformPaths::logDir() {
#if defined(_WIN32)
    const std::string localAppData{getEnvVar("LOCALAPPDATA")};
    if (!localAppData.empty()) {
        return normalizeSeps(localAppData) + "/tfm/logs";
    }
    return std::string{};
#else
    const std::string xdg{getEnvVar("XDG_STATE_HOME")};
    if (!xdg.empty()) {
        return normalizeSeps(xdg) + "/tfm/logs";
    }
    const std::string home{getEnvVar("HOME")};
    if (!home.empty()) {
        return normalizeSeps(home) + "/.local/state/tfm/logs";
    }
    return std::string{};
#endif
}

} // namespace tfm::file
