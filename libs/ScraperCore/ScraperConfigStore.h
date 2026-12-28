/// @file ScraperConfigStore.h
/// @brief Atomic JSON persistence and redaction for per-provider ScraperConfig files.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"
#include "ISecretStore.h"
#include "ScraperConfigSchema.h"
#include "ScraperTypes.h"

namespace tfm::scraper {

/// @class ScraperConfigStore
/// @brief Reads, validates, redacts, and atomically persists `<dir>/<providerId>.json`.
class ScraperConfigStore final {
public:
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxConfigBytes{64U * 1024U};

    /// @brief Construct a store rooted at configDir (e.g. "data/scrapers").
    explicit ScraperConfigStore(std::string configDir);

    /// @brief Attach an optional non-owning ISecretStore for offloading secrets.
    void setSecretStore(ISecretStore* store) noexcept { secretStore_ = store; }

    /// @brief Compute validated file path for providerId (rejects traversal/invalid IDs).
    /// @param[in] providerId Candidate scraper slug.
    /// @param[out] outPath Populated `<dir>/<id>.json` path on success.
    /// @return True if providerId is a valid ScraperId; false otherwise.
    [[nodiscard]] bool configPathFor(std::string_view providerId, std::string& outPath) const;

    /// @brief Build default ScraperConfig populated from schema defaults.
    [[nodiscard]] static ScraperConfig defaultsFor(std::string_view providerId,
                                                   const std::vector<ScraperOptionDef>& schema);

    /// @brief Serialize ScraperConfig to UTF-8 JSON (skips SectionLabel entries).
    [[nodiscard]] static std::string toJson(const ScraperConfig& config,
                                              const std::vector<ScraperOptionDef>& schema);

    /// @brief Serialize ScraperConfig with apiKey and Secret options redacted.
    [[nodiscard]] static std::string toRedactedJson(const ScraperConfig& config,
                                                      const std::vector<ScraperOptionDef>& schema);

    /// @brief Parse and validate ScraperConfig from UTF-8 JSON text against schema.
    /// @param[in] jsonText Raw JSON document.
    /// @param[in] expectedProviderId Expected `providerId` slug.
    /// @param[in] schema Provider schema used for validation and default fill.
    /// @param[out] outConfig Populated on true.
    /// @return True on valid JSON matching expectedProviderId; false otherwise.
    [[nodiscard]] static bool fromJson(std::string_view jsonText,
                                       std::string_view expectedProviderId,
                                       const std::vector<ScraperOptionDef>& schema,
                                       ScraperConfig& outConfig);

    /// @brief Load `<dir>/<providerId>.json` (missing file returns defaults with Ok).
    [[nodiscard]] tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                            std::string_view providerId,
                                            const std::vector<ScraperOptionDef>& schema,
                                            ScraperConfig& outConfig) const;

    /// @brief Atomically persist `<dir>/<providerId>.json` via IFileSystem::writeAtomic().
    [[nodiscard]] tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                            const std::vector<ScraperOptionDef>& schema,
                                            const ScraperConfig& config) const;

    /// @brief Reset `<dir>/<providerId>.json` to schema defaults.
    [[nodiscard]] tfm::file::FileError reset(tfm::file::IFileSystem& fs,
                                             std::string_view providerId,
                                             const std::vector<ScraperOptionDef>& schema) const;

private:
    std::string configDir_{};
    ISecretStore* secretStore_{nullptr};
};

} // namespace tfm::scraper
