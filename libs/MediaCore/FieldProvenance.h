/// @file FieldProvenance.h
/// @brief Per-field provider attribution, timestamps, and manual-edit locks.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace tfm::media {

/// @struct FieldOrigin
/// @brief Tracks which scraper (or manual edit) last supplied a metadata field.
struct FieldOrigin final {
    std::string providerId{};    ///< Provider slug (e.g. "tmdb", "imdb") or "manual".
    std::int64_t updatedAtMs{0}; ///< UTC epoch milliseconds when value was written.
    bool isManualEdit{false};    ///< True when user manually edited this field.
};

/// @brief Map from canonical field key (e.g. "title", "plot", "ratings") to its origin.
using FieldProvenanceMap = std::map<std::string, FieldOrigin, std::less<>>;

/// @brief Maximum number of entries allowed in a serialized FieldProvenanceMap.
inline constexpr std::size_t kMaxProvenanceEntries{64U};

/// @brief Maximum JSON payload bytes accepted by parseProvenance().
inline constexpr std::size_t kMaxProvenanceBytes{32U * 1024U};

/// @brief Record a manual user edit for field key (locks field against scraper overwrite).
void markFieldManual(FieldProvenanceMap& prov,
                     std::string_view key,
                     std::int64_t nowMs);

/// @brief Clear the manual-edit lock for field key so refreshes can update it again.
void clearFieldManual(FieldProvenanceMap& prov, std::string_view key);

/// @brief Check whether field key is currently locked by a manual edit (zero-heap, noexcept).
[[nodiscard]] bool isFieldManual(const FieldProvenanceMap& prov,
                                 std::string_view key) noexcept;

/// @brief Check whether field key is fresh relative to (nowMs, maxAgeMs) (zero-heap, noexcept).
/// @details Returns false when entry is absent, updatedAtMs <= 0, clock regressed, or expired.
[[nodiscard]] bool isFieldFresh(const FieldProvenanceMap& prov,
                                std::string_view key,
                                std::int64_t nowMs,
                                std::int64_t maxAgeMs) noexcept;

/// @brief Serialize FieldProvenanceMap to bounded UTF-8 JSON.
[[nodiscard]] std::string serializeProvenance(const FieldProvenanceMap& prov);

/// @brief Parse FieldProvenanceMap from UTF-8 JSON with strict size and count bounds.
[[nodiscard]] bool parseProvenance(std::string_view jsonText,
                                   FieldProvenanceMap& outProv);

} // namespace tfm::media
