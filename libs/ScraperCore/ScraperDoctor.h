/// @file ScraperDoctor.h
/// @brief Zero-Qt scraper provider health check coordinator with redacted diagnostics.
#pragma once

#include <cstdint>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ScraperTypes.h"

namespace tfm::scraper {

class IScraperProvider;
class RateLimiter;
class ScraperRegistry;

/// @enum ProviderHealth
/// @brief Classified health outcome returned by ScraperDoctor probes.
enum class ProviderHealth : std::uint8_t {
    Ok = 0U,        ///< Reachable and accepted credentials (or keyless provider).
    Unconfigured,   ///< Requires credentials that are currently empty.
    AuthFailed,     ///< Provider rejected credentials (HTTP 401/403).
    RateLimited,    ///< Provider returned HTTP 429.
    CircuitOpen,    ///< Local RateLimiter circuit breaker is currently open.
    BlockedUrl,     ///< Custom baseUrl failed validateBaseUrl() SSRF check.
    Unreachable,    ///< Transport error, timeout, or HTTP 5xx.
    NoHttpClient    ///< Caller did not supply an IHttpClient seam.
};

/// @struct ProviderDiag
/// @brief Redacted health diagnostic snapshot for one scraper provider.
struct ProviderDiag final {
    std::string providerId{};                      ///< Canonical ScraperId slug.
    std::string displayName{};                     ///< Human-readable provider name.
    ProviderHealth status{ProviderHealth::Unconfigured};
    std::uint32_t latencyMs{0U};                   ///< Probe round-trip time (ms).
    std::uint16_t httpStatus{0U};                  ///< Last HTTP status if reported (0 otherwise).
    bool hasApiKey{false};                         ///< True when non-empty (never exposes value).
    std::optional<std::uint32_t> quotaRemaining{}; ///< Optional provider quota snapshot.
    std::string detail{};                          ///< Short redacted diagnostic message.
};

/// @brief Convert ProviderHealth enum to a stable lowercase ASCII slug.
[[nodiscard]] std::string_view healthLabel(ProviderHealth status) noexcept;

/// @brief Format a list of ProviderDiag entries as redacted JSON array.
[[nodiscard]] std::string formatDiagJson(const std::vector<ProviderDiag>& diags);

/// @class ScraperDoctor
/// @brief Probes scraper provider reachability, SSRF guard, circuit state, and auth validity.
class ScraperDoctor final {
public:
    using ClockMsFn = std::function<std::int64_t()>;

    static constexpr std::uint32_t kMinProbeTimeoutMs{500U};
    static constexpr std::uint32_t kMaxProbeTimeoutMs{15000U};

    /// @brief Probe a single provider using its config (never emits raw credentials).
    /// @param[in,out] provider Target provider instance.
    /// @param[in] config Loaded provider configuration.
    /// @param[in] hasHttpClient False returns NoHttpClient without issuing a probe.
    /// @param[in,out] limiter Optional RateLimiter to check circuit-breaker state.
    /// @param[in] clockFn Optional monotonic millisecond clock (defaults to steady_clock).
    /// @return Redacted ProviderDiag snapshot.
    [[nodiscard]] static ProviderDiag probeOne(IScraperProvider& provider,
                                                 const ScraperConfig& config,
                                                 bool hasHttpClient,
                                                 RateLimiter* limiter = nullptr,
                                                 const ClockMsFn& clockFn = {});

    /// @brief Check whether all diagnostics represent healthy or unconfigured providers.
    [[nodiscard]] static bool allHealthyOrUnconfigured(
        const std::vector<ProviderDiag>& diags) noexcept;
};

} // namespace tfm::scraper
