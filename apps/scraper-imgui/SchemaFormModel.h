/// @file SchemaFormModel.h
/// @brief Headless editable form model driven by IScraperProvider::configSchema().
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "ScraperConfigSchema.h"
#include "ScraperTypes.h"

namespace tfm::scraperui {

/// @struct SchemaFormRow
/// @brief Single editable row generated from a ScraperOptionDef.
struct SchemaFormRow final {
    tfm::scraper::ScraperOptionDef def{};
    tfm::scraper::ScraperOptionValue value{};
};

/// @class SchemaFormModel
/// @brief Converts ScraperOptionDef[] + ScraperConfig into validated UI rows (zeroizes Secrets).
class SchemaFormModel final {
public:
    /// @brief Default constructor.
    SchemaFormModel() = default;

    /// @brief Destructor scrubbing Secret option values and API key buffer.
    ~SchemaFormModel() noexcept;

    SchemaFormModel(const SchemaFormModel&) = delete;
    SchemaFormModel& operator=(const SchemaFormModel&) = delete;

    /// @brief Populate editable rows from a provider schema and current config.
    void load(std::string_view providerId,
              const std::vector<tfm::scraper::ScraperOptionDef>& schema,
              const tfm::scraper::ScraperConfig& cfg,
              std::string_view defaultBaseUrl = {});

    /// @brief Build a validated ScraperConfig from current rows (clamping Int, validating choices).
    [[nodiscard]] tfm::scraper::ScraperConfig toConfig() const;

    /// @brief Reset all visible rows to schema defaults and clear secrets.
    void resetToDefaults();

    /// @brief Clear and securely zeroize all secret buffers (apiKey + Secret rows).
    void clearSecrets() noexcept;

    /// @brief Set draft API key and mark model dirty.
    void setApiKey(std::string_view key);

    /// @brief Access current draft API key (never log raw value).
    [[nodiscard]] std::string_view apiKey() const noexcept { return apiKey_; }

    /// @brief Set draft base URL and mark model dirty.
    void setBaseUrl(std::string_view url);

    /// @brief Canonical provider default base URL.
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept { return defaultBaseUrl_; }

    /// @brief Effective URL shown in UI (custom override when non-empty, else default).
    [[nodiscard]] std::string_view effectiveBaseUrl() const noexcept {
        return baseUrl_.empty() ? std::string_view{defaultBaseUrl_} : std::string_view{baseUrl_};
    }

    /// @brief Set draft private-base-URL opt-in flag.
    void setAllowPrivate(bool allow) noexcept;

    /// @brief Return whether private/loopback baseUrl targets are allowed.
    [[nodiscard]] bool allowPrivate() const noexcept { return allowPrivate_; }

    /// @brief Return current request timeout in milliseconds.
    [[nodiscard]] std::uint32_t timeoutMs() const noexcept { return timeoutMs_; }

    /// @brief Set request timeout clamped to [500, 120000] ms and mark form dirty.
    void setTimeoutMs(std::uint32_t ms) noexcept;

    /// @brief Update a row's value by option key (validates type and bounds).
    [[nodiscard]] bool setRowValue(std::string_view key,
                                   const tfm::scraper::ScraperOptionValue& val);

    /// @brief Access generated rows in schema order.
    [[nodiscard]] const std::vector<SchemaFormRow>& rows() const noexcept { return rows_; }

    /// @brief True when unsaved changes exist.
    [[nodiscard]] bool isDirty() const noexcept { return dirty_; }

    /// @brief Mark form clean after persisting config.
    void markClean() noexcept { dirty_ = false; }

    /// @brief Active provider slug.
    [[nodiscard]] std::string_view providerId() const noexcept { return providerId_; }

private:
    std::string providerId_{};
    std::string apiKey_{};
    std::string baseUrl_{};
    std::string defaultBaseUrl_{};
    bool allowPrivate_{false};
    std::uint32_t timeoutMs_{10000U};
    bool dirty_{false};
    std::vector<SchemaFormRow> rows_{};
};

} // namespace tfm::scraperui
