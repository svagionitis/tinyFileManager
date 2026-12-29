/// @file CapTabsView.h
/// @brief ImGui 1.86-compatible views for Metadata, Music, Artwork, Subtitles, and Trailers tabs.
#pragma once

#include <cstddef>
#include <cstdint>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "CapTabsModel.h"
#include "ScraperTypes.h"
#include "SubtitleArchive.h"

namespace tfm::scraperui {

/// @struct CapTabsState
/// @brief UI buffers and latest async results for all five capability tabs.
struct CapTabsState final {
    // Metadata tab inputs & results.
    int metaKindIdx{0}; // 0=Movie, 1=TvShow
    std::array<char, 256U> metaTitle{};
    std::array<char, 16U> metaYear{};
    std::array<char, 128U> metaExtId{};
    std::array<char, 16U> metaLang{"en"};
    std::array<char, 16U> metaCert{"US"};
    std::array<char, 512U> metaActorDir{};
    std::optional<tfm::media::Movie> lastFetchedMovie{};
    std::vector<tfm::scraper::SearchResult> metaResults{};
    std::string metaDetail{};

    // Music tab inputs & results.
    int musicKindIdx{0}; // 0=Artist, 1=Album, 2=Song
    std::array<char, 256U> musicQuery{};
    std::array<char, 128U> musicExtId{};
    std::array<char, 16U> musicLang{"en"};
    std::vector<tfm::scraper::SearchResult> musicResults{};
    std::string musicDetail{};

    // Artwork tab inputs & results.
    int artMediaKindIdx{0}; // 0=Movie, 1=TvShow, 2=Artist, 3=Album
    std::array<char, 128U> artExtId{};
    std::array<char, 16U> artLang{"en"};
    int artKindFilterIdx{0}; // 0=Any, 1=Poster, 2=Fanart, 3=Banner, 4=ClearLogo, 5=DiscArt
    std::array<char, 16U> artFilterLang{};
    int artMinWidth{0};
    int artMinHeight{0};
    int artCollisionIdx{0}; // 0=Skip, 1=Overwrite, 2=AppendIndex
    bool artTextlessOnly{false};
    bool artPreferTextless{false};
    std::array<char, 512U> artSaveDir{};
    std::string artPreviewKey{};
    std::uint32_t artPreviewTexId{0U};
    std::uint32_t artPreviewW{0U};
    std::uint32_t artPreviewH{0U};
    std::vector<tfm::scraper::ArtworkCandidate> artResults{};

    // Subtitles tab inputs & results.
    std::array<char, 512U> subVideoPath{};
    std::array<char, 32U> subHash{};
    std::uint64_t subByteSize{0U};
    std::array<char, 256U> subTitle{};
    std::array<char, 16U> subYear{};
    int subSeason{0};
    int subEpisode{0};
    std::array<char, 128U> subExtId{};
    std::array<char, 64U> subLangs{"en"};
    int subSearchModeIdx{0};
    int subHiPolicyIdx{0};
    int subEncodingIdx{0};
    int subCollisionIdx{0}; // 0=Skip, 1=Overwrite, 2=AppendIndex
    bool subAppendHi{false};
    int subArchiveEntryIdx{0};
    std::array<char, 512U> subSaveDir{};
    std::vector<tfm::scraper::SubtitleResult> subResults{};
    std::optional<tfm::scraper::SubtitleResult> subSelected{};
    std::vector<tfm::scraper::ArchiveEntry> subArchiveEntries{};
    std::string subArchiveBytes{};
    std::string subPlainText{};
    std::optional<tfm::scraper::SubtitleQuotaInfo> subQuota{};

    // Trailers tab inputs & results.
    int trlMediaKindIdx{0}; // 0=Movie, 1=TvShow
    std::array<char, 128U> trlExtId{};
    std::array<char, 16U> trlLang{"en"};
    std::array<char, 512U> trlSaveDir{};
    std::vector<tfm::scraper::TrailerResult> trlResults{};

    /// @brief Clear provider-specific tables/previews when switching providers.
    void resetForProvider();

    /// @brief Apply an async CapTaskPayload if it matches activeProviderId.
    /// @return True if applied; false if stale (provider switched mid-request).
    [[nodiscard]] bool applyPayload(const CapTaskPayload& payload,
                                    std::string_view activeProviderId);
};

/// @struct CapTabAction
/// @brief Single user action emitted from any capability tab in a frame.
enum class CapActionKind : std::uint8_t {
    None = 0U,
    MetaSearch,
    MetaFetch,
    MetaEpisodeGroups,
    MetaMovieSet,
    MetaPin,
    MetaReject,
    MetaCacheActors,
    MusicSearch,
    MusicFetch,
    ArtworkFetch,
    ArtworkSave,
    ArtworkPreview,
    SubComputeHash,
    SubSearch,
    SubDownload,
    SubExtractArchive,
    SubSavePlain,
    TrailerFetch,
    TrailerSaveStrm
};

struct CapTabAction final {
    CapActionKind kind{CapActionKind::None};
    tfm::scraper::ScraperMediaKind mediaKind{tfm::scraper::ScraperMediaKind::Movie};
    std::string extId{};
    std::string title{};
    std::string year{};
    std::string url{};
    std::size_t index{0U};
};

/// @brief Render Metadata tab contents inside an open TabItem.
void drawMetadataTab(CapTabsState& state, std::vector<CapTabAction>& actions);

/// @brief Render Music tab contents inside an open TabItem.
void drawMusicTab(CapTabsState& state, std::vector<CapTabAction>& actions);

/// @brief Render Artwork tab contents inside an open TabItem.
void drawArtworkTab(CapTabsState& state, std::vector<CapTabAction>& actions);

/// @brief Render Subtitles tab contents inside an open TabItem.
void drawSubtitlesTab(CapTabsState& state, std::vector<CapTabAction>& actions);

/// @brief Render Trailers tab contents inside an open TabItem.
void drawTrailersTab(CapTabsState& state, std::vector<CapTabAction>& actions);

} // namespace tfm::scraperui
