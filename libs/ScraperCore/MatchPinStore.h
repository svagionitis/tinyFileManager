/// @file MatchPinStore.h
/// @brief Persistent atomic JSON store for user-pinned external IDs and rejected search candidates.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "MediaValueObjects.h"
#include "ScraperTypes.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::scraper {

/// @struct MatchPinKey
/// @brief Normalized media lookup key for match pins and rejections.
struct MatchPinKey final {
    ScraperMediaKind mediaKind{ScraperMediaKind::Movie};
    std::string normalizedTitle{};
    std::optional<tfm::media::ReleaseYear> year{};
};

/// @struct MatchPinEntry
/// @brief Stored pin and candidate rejection list for a single MatchPinKey.
struct MatchPinEntry final {
    std::optional<tfm::media::ExternalId> pinnedId{};
    std::string pinnedProvider{};
    std::vector<std::string> rejectedKeys{}; ///< "<provider>:<id>" entries.
    std::int64_t updatedAtMs{0};
};

/// @class MatchPinStore
/// @brief Bounded, traversal-safe JSON store for manual scrape pins and candidate rejections.
class MatchPinStore final {
public:
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxFileBytes{256U * 1024U};
    static constexpr std::size_t kMaxEntries{2048U};
    static constexpr std::size_t kMaxRejectionsPerKey{64U};

    /// @brief Normalize a media title (ASCII lowercase, collapsed separators, trimmed).
    /// @param[in] title Raw title string.
    /// @return Canonical lowercase normalized title.
    [[nodiscard]] static std::string normalizeTitle(std::string_view title);

    /// @brief Build a canonical MatchPinKey string "<kind>:<normTitle>[:<year>]".
    /// @param[in] kind Media kind.
    /// @param[in] title Raw or normalized title.
    /// @param[in] year Optional release year.
    /// @return Canonical map key string.
    [[nodiscard]] static std::string makeKey(ScraperMediaKind kind,
                                             std::string_view title,
                                             std::optional<tfm::media::ReleaseYear> year);

    /// @brief Build a canonical rejection key "<provider>:<externalId>".
    /// @param[in] providerId Provider slug (lowercased).
    /// @param[in] externalId Provider external ID string.
    /// @return Canonical rejection key.
    [[nodiscard]] static std::string makeRejectKey(std::string_view providerId,
                                                   std::string_view externalId);

    /// @brief Load entries from an atomic JSON file. Leaves existing state intact on failure.
    /// @param[in] fs Filesystem seam.
    /// @param[in] filePath Target JSON file path (rejects empty, NUL, or ".." traversal).
    /// @return True on valid load; false on invalid path, oversized file, or malformed JSON.
    [[nodiscard]] bool load(const tfm::file::IFileSystem& fs, std::string_view filePath);

    /// @brief Persist entries atomically to a JSON file.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] filePath Target JSON file path (rejects empty, NUL, or ".." traversal).
    /// @return True on atomic write success.
    [[nodiscard]] bool save(tfm::file::IFileSystem& fs, std::string_view filePath) const;

    /// @brief Pin an external ID for the given query key.
    /// @param[in] key Lookup key.
    /// @param[in] providerId Originating scraper slug.
    /// @param[in] extId External ID to pin.
    /// @param[in] nowMs Timestamp in epoch milliseconds.
    /// @return True if stored; false if key invalid or kMaxEntries limit reached for new key.
    bool pinMatch(const MatchPinKey& key,
                  std::string_view providerId,
                  const tfm::media::ExternalId& extId,
                  std::int64_t nowMs);

    /// @brief Remove any pinned external ID for the given key (keeps rejections if any).
    /// @param[in] key Lookup key.
    /// @return True if a pin was removed.
    bool unpinMatch(const MatchPinKey& key);

    /// @brief Mark a candidate "<provider>:<id>" as rejected for the given key.
    /// @param[in] key Lookup key.
    /// @param[in] providerId Provider slug.
    /// @param[in] extId Rejected external ID.
    /// @param[in] nowMs Timestamp in epoch milliseconds.
    /// @return True if added or already present; false if invalid or capacity reached.
    bool rejectCandidate(const MatchPinKey& key,
                         std::string_view providerId,
                         const tfm::media::ExternalId& extId,
                         std::int64_t nowMs);

    /// @brief Remove all candidate rejections for the given key.
    /// @param[in] key Lookup key.
    void clearRejections(const MatchPinKey& key);

    /// @brief Return sorted snapshot copies of all stored (mapKey, entry) pairs.
    [[nodiscard]] std::vector<std::pair<std::string, MatchPinEntry>> listEntries() const;

    /// @brief Remove any pinned external ID addressed by raw canonical map key.
    /// @param[in] mapKey Canonical key from listEntries().
    /// @return True if a pin was removed.
    bool unpinKey(std::string_view mapKey);

    /// @brief Clear all candidate rejections addressed by raw canonical map key.
    /// @param[in] mapKey Canonical key from listEntries().
    /// @return True if rejections were cleared.
    bool clearRejKey(std::string_view mapKey);

    /// @brief Look up a pinned external ID for the given key.
    /// @param[in] key Lookup key.
    /// @param[out] outProvider Optional destination for pinned provider slug.
    /// @return Pinned ExternalId if present, else std::nullopt.
    [[nodiscard]] std::optional<tfm::media::ExternalId> lookupPin(
        const MatchPinKey& key,
        std::string* outProvider = nullptr) const;

    /// @brief Check whether a candidate is rejected for the given key.
    /// @param[in] key Lookup key.
    /// @param[in] providerId Candidate provider slug.
    /// @param[in] extId Candidate external ID.
    /// @return True iff candidate appears in the rejection list for key.
    [[nodiscard]] bool isRejected(const MatchPinKey& key,
                                  std::string_view providerId,
                                  const tfm::media::ExternalId& extId) const noexcept;

    /// @brief Return number of stored key entries.
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

    /// @brief Clear all stored entries in memory.
    void clear() noexcept { entries_.clear(); }

private:
    std::map<std::string, MatchPinEntry, std::less<>> entries_{};
};

} // namespace tfm::scraper
