/// @file MediaServerRefresh.cpp
/// @brief Implementation of zero-Qt Jellyfin, Emby, and Plex library refresh client.
#include "MediaServerRefresh.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "AsciiUtils.h"
#include "IHttpClient.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] bool hasControlChars(std::string_view text) noexcept {
    for (const char ch : text) {
        const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        if ((byte < 0x20U) || (byte == 0x7FU)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool isValidPlexSection(std::string_view id) noexcept {
    if (id.empty()) {
        return true;
    }
    if (id.size() > 12U) {
        return false;
    }
    for (const char ch : id) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string trimTrailingSlashes(std::string_view url) {
    std::string out{url};
    while (!out.empty() && (out.back() == '/')) {
        out.pop_back();
    }
    return out;
}

[[nodiscard]] ServerRefreshResult mapHttpResult(std::uint16_t statusCode, std::string_view label) {
    if ((statusCode == 401U) || (statusCode == 403U)) {
        return ServerRefreshResult{
            ServerRefreshError::AuthFailed, statusCode,
            std::string{label} + " authentication failed"};
    }
    if ((statusCode < 200U) || (statusCode >= 300U)) {
        return ServerRefreshResult{
            ServerRefreshError::HttpError, statusCode,
            std::string{label} + " HTTP error " + std::to_string(statusCode)};
    }
    return ServerRefreshResult{
        ServerRefreshError::Ok, statusCode,
        std::string{label} + " refresh triggered"};
}

} // namespace

bool MediaServerRefresh::validateConfig(const MediaServerConfig& cfg) noexcept {
    if (cfg.baseUrl.empty() || hasControlChars(cfg.baseUrl) ||
        hasControlChars(cfg.apiKey) || hasControlChars(cfg.plexSectionId)) {
        return false;
    }
    if ((cfg.kind == MediaServerKind::Plex) && !isValidPlexSection(cfg.plexSectionId)) {
        return false;
    }

    const std::string_view url{cfg.baseUrl};
    std::size_t hostStart{0U};
    if ((url.size() > 7U) && tfm::file::equalsIgnoreCase(url.substr(0U, 7U), "http://")) {
        hostStart = 7U;
    } else if ((url.size() > 8U) && tfm::file::equalsIgnoreCase(url.substr(0U, 8U), "https://")) {
        hostStart = 8U;
    } else {
        return false;
    }

    const std::string_view rest{url.substr(hostStart)};
    if (rest.empty() || (rest.front() == '/') || (rest.front() == '?') || (rest.front() == '#')) {
        return false;
    }
    return true;
}

bool MediaServerRefresh::parseKind(std::string_view slug, MediaServerKind& outKind) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "jellyfin")) {
        outKind = MediaServerKind::Jellyfin;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "emby")) {
        outKind = MediaServerKind::Emby;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "plex")) {
        outKind = MediaServerKind::Plex;
        return true;
    }
    return false;
}

std::string_view MediaServerRefresh::kindSlug(MediaServerKind kind) noexcept {
    switch (kind) {
        case MediaServerKind::Jellyfin:
            return "jellyfin";
        case MediaServerKind::Emby:
            return "emby";
        case MediaServerKind::Plex:
            return "plex";
    }
    return "jellyfin";
}

ServerRefreshResult MediaServerRefresh::refresh(IHttpClient& http, const MediaServerConfig& cfg) {
    if (!validateConfig(cfg)) {
        return ServerRefreshResult{
            ServerRefreshError::InvalidConfig, 0U, "Invalid media server configuration"};
    }

    const std::string base{trimTrailingSlashes(cfg.baseUrl)};
    HttpRequest req{};
    req.maxBodyBytes = 64U * 1024U;
    req.timeoutMs = cfg.timeoutMs;
    HttpResponse resp{};
    bool ok{false};

    if (cfg.kind == MediaServerKind::Jellyfin) {
        req.url = base + "/Library/Refresh";
        req.headers.emplace_back("Content-Type", "application/json");
        if (!cfg.apiKey.empty()) {
            req.headers.emplace_back("X-Emby-Token", cfg.apiKey);
        }
        ok = http.post(req, "{}", resp);
    } else if (cfg.kind == MediaServerKind::Emby) {
        req.url = base + "/emby/Library/Refresh";
        req.headers.emplace_back("Content-Type", "application/json");
        if (!cfg.apiKey.empty()) {
            req.headers.emplace_back("X-Emby-Token", cfg.apiKey);
        }
        ok = http.post(req, "{}", resp);
    } else {
        const std::string section{cfg.plexSectionId.empty() ? std::string{"all"} : cfg.plexSectionId};
        req.url = base + "/library/sections/" + section + "/refresh";
        if (!cfg.apiKey.empty()) {
            req.headers.emplace_back("X-Plex-Token", cfg.apiKey);
        }
        ok = http.get(req, resp);
    }

    const std::string_view label{kindSlug(cfg.kind)};
    if (!ok) {
        return ServerRefreshResult{
            ServerRefreshError::TransportError, 0U,
            std::string{label} + " transport failure"};
    }
    return mapHttpResult(resp.statusCode, label);
}

} // namespace tfm::scraper
