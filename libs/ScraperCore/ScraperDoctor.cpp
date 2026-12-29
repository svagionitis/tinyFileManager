/// @file ScraperDoctor.cpp
/// @brief Implementation of zero-Qt redacted scraper health diagnostics.
#include "ScraperDoctor.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "IScraper.h"
#include "RateLimiter.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] std::int64_t defaultClockMs() noexcept {
    const auto now{std::chrono::steady_clock::now().time_since_epoch()};
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

void appendJsonStr(std::string& out, std::string_view raw) {
    out.push_back('"');
    for (const char ch : raw) {
        const auto byte{static_cast<std::uint8_t>(ch)};
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (byte >= 0x20U) {
                    out.push_back(ch);
                }
                break;
        }
    }
    out.push_back('"');
}

[[nodiscard]] ProviderHealth mapError(ScraperError err, bool hasKey) noexcept {
    switch (err) {
        case ScraperError::Ok:
        case ScraperError::NotFound:
            return ProviderHealth::Ok;
        case ScraperError::Unauthorized:
            return hasKey ? ProviderHealth::AuthFailed : ProviderHealth::Unconfigured;
        case ScraperError::InvalidConfig:
            return ProviderHealth::Unconfigured;
        case ScraperError::RateLimited:
            return ProviderHealth::RateLimited;
        case ScraperError::NetworkError:
        case ScraperError::ParseError:
        case ScraperError::Canceled:
        case ScraperError::NotSupported:
            return ProviderHealth::Unreachable;
    }
    return ProviderHealth::Unreachable;
}

} // namespace

std::string_view healthLabel(ProviderHealth status) noexcept {
    switch (status) {
        case ProviderHealth::Ok:           return "ok";
        case ProviderHealth::Unconfigured: return "unconfigured";
        case ProviderHealth::AuthFailed:   return "auth_failed";
        case ProviderHealth::RateLimited:  return "rate_limited";
        case ProviderHealth::CircuitOpen:  return "circuit_open";
        case ProviderHealth::BlockedUrl:   return "blocked_url";
        case ProviderHealth::Unreachable:  return "unreachable";
        case ProviderHealth::NoHttpClient: return "no_http_client";
    }
    return "unreachable";
}

std::string formatDiagJson(const std::vector<ProviderDiag>& diags) {
    std::string out{};
    out.reserve(diags.size() * 128U + 4U);
    out.push_back('[');
    for (std::size_t i{0U}; i < diags.size(); ++i) {
        const ProviderDiag& d{diags[i]};
        if (i > 0U) {
            out.push_back(',');
        }
        out += "{\"id\":";
        appendJsonStr(out, d.providerId);
        out += ",\"name\":";
        appendJsonStr(out, d.displayName);
        out += ",\"status\":";
        appendJsonStr(out, healthLabel(d.status));
        out += ",\"latencyMs\":" + std::to_string(d.latencyMs);
        out += ",\"httpStatus\":" + std::to_string(d.httpStatus);
        out += std::string{",\"hasApiKey\":"} + (d.hasApiKey ? "true" : "false");
        if (d.quotaRemaining.has_value()) {
            out += ",\"quotaRemaining\":" + std::to_string(*d.quotaRemaining);
        }
        out += ",\"detail\":";
        appendJsonStr(out, d.detail);
        out.push_back('}');
    }
    out += "]\n";
    return out;
}

ProviderDiag ScraperDoctor::probeOne(IScraperProvider& provider,
                                     const ScraperConfig& config,
                                     bool hasHttpClient,
                                     RateLimiter* limiter,
                                     const ClockMsFn& clockFn) {
    ProviderDiag diag{};
    diag.providerId = provider.id().str();
    diag.displayName = std::string{provider.displayName()};
    diag.hasApiKey = !config.apiKey.empty();

    if (!config.baseUrl.empty() &&
        (validateBaseUrl(config.baseUrl, config.allowPrivateBaseUrl) != UrlGuardResult::Ok)) {
        diag.status = ProviderHealth::BlockedUrl;
        diag.detail = "Custom baseUrl rejected by SSRF guard";
        return diag;
    }

    if (!hasHttpClient) {
        diag.status = ProviderHealth::NoHttpClient;
        diag.detail = "No HTTP client configured";
        return diag;
    }

    if ((limiter != nullptr) && !limiter->tryAcquire(diag.providerId)) {
        diag.status = ProviderHealth::CircuitOpen;
        diag.detail = "Rate limiter or circuit breaker active";
        return diag;
    }

    ScraperConfig probeCfg{config};
    probeCfg.timeoutMs = std::clamp(config.timeoutMs, kMinProbeTimeoutMs, kMaxProbeTimeoutMs);
    provider.configure(probeCfg);

    const std::int64_t startMs{clockFn ? clockFn() : defaultClockMs()};
    ScraperError err{ScraperError::NotSupported};

    const ScraperCaps caps{provider.capabilities()};
    if (caps.metadata) {
        if (auto* meta{dynamic_cast<IMetadataScraper*>(&provider)}) {
            ScraperQuery q{};
            q.title = "Matrix";
            q.mediaKind = ScraperMediaKind::Movie;
            std::vector<SearchResult> results{};
            err = meta->search(q, results);
        }
    } else if (caps.music) {
        if (auto* music{dynamic_cast<IMusicScraper*>(&provider)}) {
            ScraperQuery q{};
            q.title = "Beatles";
            q.mediaKind = ScraperMediaKind::Artist;
            std::vector<SearchResult> results{};
            err = music->searchMusic(q, results);
        }
    } else if (caps.subtitles) {
        if (auto* subs{dynamic_cast<ISubtitleScraper*>(&provider)}) {
            ScraperQuery q{};
            q.title = "Matrix";
            std::vector<SubtitleResult> outSubs{};
            err = subs->searchSubtitles(q, outSubs);
        }
    } else if (caps.artwork) {
        if (auto* art{dynamic_cast<IArtworkScraper*>(&provider)}) {
            const tfm::media::ExternalId id{"603", tfm::media::ExternalProvider::Tmdb, true};
            std::vector<tfm::media::ArtworkRef> refs{};
            err = art->fetchArtwork(
                id, ScraperMediaKind::Movie, ScrapeOptions::withLanguage(LanguageCode::english()), refs);
        }
    } else if (caps.trailers) {
        if (auto* tr{dynamic_cast<ITrailerScraper*>(&provider)}) {
            const tfm::media::ExternalId id{"603", tfm::media::ExternalProvider::Tmdb, true};
            std::vector<TrailerResult> outTr{};
            err = tr->fetchTrailers(
                id, ScrapeOptions::withLanguage(LanguageCode::english()), outTr);
        }
    }

    const std::int64_t endMs{clockFn ? clockFn() : defaultClockMs()};
    if (endMs > startMs) {
        const std::uint64_t diff{static_cast<std::uint64_t>(endMs - startMs)};
        diag.latencyMs = (diff > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(diff);
    }

    diag.status = mapError(err, diag.hasApiKey);
    switch (diag.status) {
        case ProviderHealth::Ok:           diag.detail = "Reachable"; break;
        case ProviderHealth::Unconfigured: diag.detail = "API key or credential not configured"; break;
        case ProviderHealth::AuthFailed:   diag.detail = "Credentials rejected by provider"; break;
        case ProviderHealth::RateLimited:  diag.detail = "Provider rate limit hit (HTTP 429)"; break;
        case ProviderHealth::Unreachable:  diag.detail = "Endpoint unreachable or returned error"; break;
        case ProviderHealth::CircuitOpen:
        case ProviderHealth::BlockedUrl:
        case ProviderHealth::NoHttpClient: break;
    }
    return diag;
}

bool ScraperDoctor::allHealthyOrUnconfigured(const std::vector<ProviderDiag>& diags) noexcept {
    for (const ProviderDiag& d : diags) {
        if ((d.status != ProviderHealth::Ok) && (d.status != ProviderHealth::Unconfigured)) {
            return false;
        }
    }
    return true;
}

} // namespace tfm::scraper
