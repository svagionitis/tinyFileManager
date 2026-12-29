/// @file CapTabsModel.h
/// @brief Headless query builders, filters, and payloads for capability-driven tabs (zero Qt/ImGui).
#pragma once

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ActorThumbCache.h"
#include "BatchRetryRunner.h"
#include "EpisodeOrdering.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "SubtitleArchive.h"
#include "SubtitleEncoding.h"

namespace tfm::scraperui {

/// @enum CapResultKind
/// @brief Discriminator identifying which payload field of CapTaskPayload is populated.
enum class CapResultKind : std::uint8_t {
    None = 0U,
    MetaSearch,
    MetaDetail,
    MusicSearch,
    MusicDetail,
    ArtworkList,
    SubtitleList,
    SubtitleArchive,
    TrailerList,
    MovieHash,
    ArtworkPreview
};

/// @struct CapTaskPayload
/// @brief Typed async result produced by capability tab worker jobs.
struct CapTaskPayload final {
    CapResultKind kind{CapResultKind::None};
    std::string providerId{};
    std::vector<tfm::scraper::SearchResult> searchResults{};
    std::string detailText{};
    std::vector<tfm::scraper::ArtworkCandidate> artwork{};
    std::vector<tfm::scraper::SubtitleResult> subtitles{};
    std::vector<tfm::scraper::ArchiveEntry> archiveEntries{};
    std::string archiveBytes{};
    std::string plainSubtitleText{};
    std::optional<tfm::scraper::SubtitleQuotaInfo> subtitleQuota{};
    std::vector<tfm::scraper::TrailerResult> trailers{};
    std::string computedHash{};
    std::uint64_t computedSize{0U};
    std::string previewKey{};
    std::uint32_t previewWidth{0U};
    std::uint32_t previewHeight{0U};
    std::vector<std::uint8_t> previewRgba{};
    std::optional<tfm::media::Movie> fetchedMovie{};
};

/// @struct MetaQueryInput
/// @brief Raw UI form inputs used to build a validated ScraperQuery.
struct MetaQueryInput final {
    tfm::scraper::ScraperMediaKind mediaKind{tfm::scraper::ScraperMediaKind::Movie};
    std::string title{};
    std::string year{};
    std::string externalId{};
    std::string language{"en"};
    std::string certCountry{"US"};
};

/// @struct SubQueryInput
/// @brief Raw UI form inputs used to build a validated SubtitleQuery.
struct SubQueryInput final {
    std::string movieHash{};
    std::uint64_t movieByteSize{0U};
    std::string title{};
    std::string year{};
    std::int32_t season{0};
    std::int32_t episode{0};
    std::string externalId{};
    std::string languages{"en"};
    tfm::scraper::SubtitleSearchMode searchMode{tfm::scraper::SubtitleSearchMode::HashThenName};
    tfm::scraper::HearingImpairedPolicy hiPolicy{tfm::scraper::HearingImpairedPolicy::Include};
};

/// @struct ArtworkFilter
/// @brief Filter/sort options applied to fetched ArtworkCandidate lists.
struct ArtworkFilter final {
    bool filterByKind{false};
    tfm::media::ArtworkKind kind{tfm::media::ArtworkKind::Poster};
    std::string language{};
    bool textlessOnly{false};
    bool preferTextless{false};
    std::uint32_t minWidth{0U};
    std::uint32_t minHeight{0U};
};

/// @brief Validate and convert UI metadata/music inputs into a ScraperQuery.
[[nodiscard]] bool buildScraperQuery(const MetaQueryInput& in,
                                     tfm::scraper::ScraperQuery& out,
                                     std::string& err);

/// @brief Validate and convert UI subtitle inputs into a SubtitleQuery.
[[nodiscard]] bool buildSubtitleQuery(const SubQueryInput& in,
                                      tfm::scraper::SubtitleQuery& out,
                                      std::string& err);

/// @brief Filter and optionally prioritize textless artwork candidates.
[[nodiscard]] std::vector<tfm::scraper::ArtworkCandidate> filterArtwork(
    const std::vector<tfm::scraper::ArtworkCandidate>& items,
    const ArtworkFilter& filter);

/// @brief Format a validated http/https URL as a single-line Kodi .strm payload.
/// @return Empty string if url is empty, uses a non-http(s) scheme, or contains control chars.
[[nodiscard]] std::string formatStrmContent(std::string_view url);

/// @brief Validate a target directory path rejecting empty, NUL bytes, and ".." segments.
[[nodiscard]] bool isSafeOutputDir(std::string_view dir) noexcept;

/// @brief Return a short ASCII label for ArtworkKind.
[[nodiscard]] std::string_view artworkKindLabel(tfm::media::ArtworkKind kind) noexcept;

/// @brief Return true when a CapTaskPayload matches the currently selected provider slug.
[[nodiscard]] bool matchesActiveProv(const CapTaskPayload& payload,
                                     std::string_view activeProviderId) noexcept;

/// @brief Format EpisodeGroup list as readable multi-line preview text.
[[nodiscard]] std::string formatEpisodeGroups(
    const std::vector<tfm::media::EpisodeGroup>& groups);

/// @brief Format MovieSetResult (collection info + member titles) as preview text.
[[nodiscard]] std::string formatMovieSetResult(const tfm::scraper::MovieSetResult& res);

/// @brief Format Artist detail as readable preview text.
[[nodiscard]] std::string formatArtistDetail(const tfm::media::Artist& artist);

/// @brief Format Album detail including numbered tracklist as preview text.
[[nodiscard]] std::string formatAlbumDetail(const tfm::media::Album& album);

/// @brief Format Song detail as readable preview text.
[[nodiscard]] std::string formatSongDetail(const tfm::media::Song& song);

/// @brief Map UI subtitle encoding combo index to SubtitleEncoding enum.
[[nodiscard]] tfm::scraper::SubtitleEncoding mapSubEncodingIdx(int idx) noexcept;

/// @brief Map UI collision combo index (0=Skip, 1=Overwrite, 2=Append) to ArtworkCollisionPolicy.
[[nodiscard]] tfm::scraper::ArtworkCollisionPolicy mapArtCollisionIdx(int idx) noexcept;

/// @brief Map UI collision combo index (0=Skip, 1=Overwrite, 2=Append) to SubtitleCollisionPolicy.
[[nodiscard]] tfm::scraper::SubtitleCollisionPolicy mapSubCollisionIdx(int idx) noexcept;

/// @brief Map a ScraperError from a live retry call to a RetryDisposition.
[[nodiscard]] tfm::scraper::RetryDisposition mapRetryError(
    tfm::scraper::ScraperError err) noexcept;

/// @brief Format an ActorCacheReport summary line for the UI log pane.
[[nodiscard]] std::string formatActorReport(const tfm::scraper::ActorCacheReport& rep);

} // namespace tfm::scraperui
