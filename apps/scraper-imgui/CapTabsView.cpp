/// @file CapTabsView.cpp
/// @brief ImGui 1.86-compatible tab renderers for Metadata, Music, Artwork, Subtitles, Trailers.
#include "CapTabsView.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

namespace tfm::scraperui {

namespace {

tfm::scraper::ScraperMediaKind metaKindFromIdx(int idx) noexcept {
    return (idx == 1) ? tfm::scraper::ScraperMediaKind::TvShow
                      : tfm::scraper::ScraperMediaKind::Movie;
}

tfm::scraper::ScraperMediaKind musicKindFromIdx(int idx) noexcept {
    if (idx == 1) {
        return tfm::scraper::ScraperMediaKind::Album;
    }
    if (idx == 2) {
        return tfm::scraper::ScraperMediaKind::Song;
    }
    return tfm::scraper::ScraperMediaKind::Artist;
}

tfm::scraper::ScraperMediaKind artKindFromIdx(int idx) noexcept {
    if (idx == 1) {
        return tfm::scraper::ScraperMediaKind::TvShow;
    }
    if (idx == 2) {
        return tfm::scraper::ScraperMediaKind::Artist;
    }
    if (idx == 3) {
        return tfm::scraper::ScraperMediaKind::Album;
    }
    return tfm::scraper::ScraperMediaKind::Movie;
}

tfm::media::ArtworkKind artFilterKind(int idx) noexcept {
    switch (idx) {
        case 1:
            return tfm::media::ArtworkKind::Poster;
        case 2:
            return tfm::media::ArtworkKind::Fanart;
        case 3:
            return tfm::media::ArtworkKind::Banner;
        case 4:
            return tfm::media::ArtworkKind::ClearLogo;
        case 5:
            return tfm::media::ArtworkKind::DiscArt;
        default:
            return tfm::media::ArtworkKind::Poster;
    }
}

void drawDetailBox(const char* id, const std::string& text) {
    ImGui::BeginChild(id, ImVec2{0.0F, 0.0F}, true);
    if (text.empty()) {
        ImGui::TextDisabled("No detail loaded yet.");
    } else {
        ImGui::TextWrapped("%s", text.c_str());
    }
    ImGui::EndChild();
}

} // namespace

void CapTabsState::resetForProvider() {
    metaResults.clear();
    metaDetail.clear();
    lastFetchedMovie.reset();
    musicResults.clear();
    musicDetail.clear();
    artResults.clear();
    subResults.clear();
    subArchiveEntries.clear();
    subArchiveBytes.clear();
    subPlainText.clear();
    subArchiveEntryIdx = 0;
    subSelected.reset();
    subQuota.reset();
    artPreviewKey.clear();
    artPreviewTexId = 0U;
    artPreviewW = 0U;
    artPreviewH = 0U;
    trlResults.clear();
}

bool CapTabsState::applyPayload(const CapTaskPayload& payload,
                                std::string_view activeProviderId) {
    if (!matchesActiveProv(payload, activeProviderId)) {
        return false;
    }
    switch (payload.kind) {
        case CapResultKind::MetaSearch:
            metaResults = payload.searchResults;
            return true;
        case CapResultKind::MetaDetail:
            metaDetail = payload.detailText;
            if (payload.fetchedMovie.has_value()) {
                lastFetchedMovie = payload.fetchedMovie;
            }
            return true;
        case CapResultKind::MusicSearch:
            musicResults = payload.searchResults;
            return true;
        case CapResultKind::MusicDetail:
            musicDetail = payload.detailText;
            return true;
        case CapResultKind::ArtworkList:
            artResults = payload.artwork;
            return true;
        case CapResultKind::ArtworkPreview:
            return true;
        case CapResultKind::SubtitleList:
            subResults = payload.subtitles;
            return true;
        case CapResultKind::SubtitleArchive:
            subArchiveEntries = payload.archiveEntries;
            subArchiveBytes = payload.archiveBytes;
            subPlainText = payload.plainSubtitleText;
            subArchiveEntryIdx = 0;
            subQuota = payload.subtitleQuota;
            return true;
        case CapResultKind::TrailerList:
            trlResults = payload.trailers;
            return true;
        case CapResultKind::MovieHash:
            subByteSize = payload.computedSize;
            subHash.fill('\0');
            {
                const std::size_t n{(payload.computedHash.size() < (subHash.size() - 1U))
                                        ? payload.computedHash.size()
                                        : (subHash.size() - 1U)};
                for (std::size_t i{0U}; i < n; ++i) {
                    subHash[i] = payload.computedHash[i];
                }
            }
            return true;
        case CapResultKind::None:
        default:
            return false;
    }
}

void drawMetadataTab(CapTabsState& state, std::vector<CapTabAction>& actions) {
    static constexpr const char* kKinds[]{"Movie", "TvShow"};
    ImGui::Combo("Kind##Meta", &state.metaKindIdx, kKinds, 2);
    ImGui::InputText("Title##Meta", state.metaTitle.data(), state.metaTitle.size());
    ImGui::InputText("Year##Meta", state.metaYear.data(), state.metaYear.size());
    ImGui::InputText("External ID##Meta", state.metaExtId.data(), state.metaExtId.size());
    ImGui::InputText("Language##Meta", state.metaLang.data(), state.metaLang.size());
    ImGui::InputText("Cert Country##Meta", state.metaCert.data(), state.metaCert.size());

    const tfm::scraper::ScraperMediaKind kind{metaKindFromIdx(state.metaKindIdx)};
    if (ImGui::Button("Search##Meta")) {
        actions.push_back(CapTabAction{CapActionKind::MetaSearch, kind});
    }
    ImGui::SameLine();
    if (ImGui::Button("Fetch by ID##Meta")) {
        actions.push_back(CapTabAction{CapActionKind::MetaFetch, kind, state.metaExtId.data()});
    }
    ImGui::SameLine();
    if (ImGui::Button("Episode Groups")) {
        actions.push_back(CapTabAction{
            CapActionKind::MetaEpisodeGroups,
            tfm::scraper::ScraperMediaKind::TvShow,
            state.metaExtId.data()});
    }
    ImGui::SameLine();
    if (ImGui::Button("Movie Set")) {
        actions.push_back(CapTabAction{
            CapActionKind::MetaMovieSet,
            tfm::scraper::ScraperMediaKind::Movie,
            state.metaExtId.data()});
    }
    if (state.lastFetchedMovie.has_value()) {
        ImGui::InputText("Actors Dir##Meta", state.metaActorDir.data(), state.metaActorDir.size());
        ImGui::SameLine();
        if (ImGui::Button("Cache Actors")) {
            actions.push_back(CapTabAction{CapActionKind::MetaCacheActors});
        }
    }

    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable};
    if (ImGui::BeginTable("MetaTable", 5, kFlags, ImVec2{0.0F, 140.0F})) {
        ImGui::TableSetupColumn("Title");
        ImGui::TableSetupColumn("Year");
        ImGui::TableSetupColumn("External ID");
        ImGui::TableSetupColumn("Score");
        ImGui::TableSetupColumn("Actions");
        ImGui::TableHeadersRow();
        for (std::size_t i{0U}; i < state.metaResults.size(); ++i) {
            const tfm::scraper::SearchResult& r{state.metaResults[i]};
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.title.c_str());
            ImGui::TableNextColumn();
            if (r.year.has_value()) {
                ImGui::Text("%u", static_cast<unsigned int>(r.year->value()));
            } else {
                ImGui::TextUnformatted("-");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.externalId.id.c_str());
            ImGui::TableNextColumn();
            if (r.score.has_value()) {
                ImGui::Text("%.2f", static_cast<double>(r.score->value()));
            } else {
                ImGui::TextUnformatted("-");
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Fetch")) {
                actions.push_back(
                    CapTabAction{CapActionKind::MetaFetch, kind, r.externalId.id});
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Pin")) {
                CapTabAction a{CapActionKind::MetaPin, kind, r.externalId.id};
                a.title = r.title;
                if (r.year.has_value()) {
                    a.year = std::to_string(static_cast<unsigned int>(r.year->value()));
                }
                actions.push_back(std::move(a));
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Reject")) {
                CapTabAction a{CapActionKind::MetaReject, kind, r.externalId.id};
                a.title = r.title;
                if (r.year.has_value()) {
                    a.year = std::to_string(static_cast<unsigned int>(r.year->value()));
                }
                actions.push_back(std::move(a));
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    drawDetailBox("MetaDetail", state.metaDetail);
}

void drawMusicTab(CapTabsState& state, std::vector<CapTabAction>& actions) {
    static constexpr const char* kKinds[]{"Artist", "Album", "Song"};
    ImGui::Combo("Kind##Music", &state.musicKindIdx, kKinds, 3);
    ImGui::InputText("Query##Music", state.musicQuery.data(), state.musicQuery.size());
    ImGui::InputText("External ID##Music", state.musicExtId.data(), state.musicExtId.size());
    ImGui::InputText("Language##Music", state.musicLang.data(), state.musicLang.size());

    const tfm::scraper::ScraperMediaKind kind{musicKindFromIdx(state.musicKindIdx)};
    if (ImGui::Button("Search##Music")) {
        actions.push_back(CapTabAction{CapActionKind::MusicSearch, kind});
    }
    ImGui::SameLine();
    if (ImGui::Button("Fetch by ID##Music")) {
        actions.push_back(CapTabAction{CapActionKind::MusicFetch, kind, state.musicExtId.data()});
    }

    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable};
    if (ImGui::BeginTable("MusicTable", 4, kFlags, ImVec2{0.0F, 140.0F})) {
        ImGui::TableSetupColumn("Title");
        ImGui::TableSetupColumn("Year");
        ImGui::TableSetupColumn("External ID");
        ImGui::TableSetupColumn("Action");
        ImGui::TableHeadersRow();
        for (std::size_t i{0U}; i < state.musicResults.size(); ++i) {
            const tfm::scraper::SearchResult& r{state.musicResults[i]};
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.title.c_str());
            ImGui::TableNextColumn();
            if (r.year.has_value()) {
                ImGui::Text("%u", static_cast<unsigned int>(r.year->value()));
            } else {
                ImGui::TextUnformatted("-");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.externalId.id.c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Fetch")) {
                actions.push_back(
                    CapTabAction{CapActionKind::MusicFetch, kind, r.externalId.id});
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    drawDetailBox("MusicDetail", state.musicDetail);
}

void drawArtworkTab(CapTabsState& state, std::vector<CapTabAction>& actions) {
    static constexpr const char* kMediaKinds[]{"Movie", "TvShow", "Artist", "Album"};
    static constexpr const char* kArtKinds[]{
        "Any", "Poster", "Fanart", "Banner", "ClearLogo", "DiscArt"};
    ImGui::Combo("Media##Art", &state.artMediaKindIdx, kMediaKinds, 4);
    ImGui::InputText("External ID##Art", state.artExtId.data(), state.artExtId.size());
    ImGui::InputText("Language##Art", state.artLang.data(), state.artLang.size());
    if (ImGui::Button("Fetch Artwork")) {
        actions.push_back(CapTabAction{
            CapActionKind::ArtworkFetch,
            artKindFromIdx(state.artMediaKindIdx),
            state.artExtId.data()});
    }
    ImGui::Separator();
    ImGui::Combo("Filter Kind##Art", &state.artKindFilterIdx, kArtKinds, 6);
    ImGui::InputText("Filter Lang##Art", state.artFilterLang.data(), state.artFilterLang.size());
    ImGui::InputInt("Min Width##Art", &state.artMinWidth);
    ImGui::InputInt("Min Height##Art", &state.artMinHeight);
    if (state.artMinWidth < 0) {
        state.artMinWidth = 0;
    }
    if (state.artMinHeight < 0) {
        state.artMinHeight = 0;
    }
    ImGui::Checkbox("Textless Only##Art", &state.artTextlessOnly);
    ImGui::SameLine();
    ImGui::Checkbox("Prefer Textless##Art", &state.artPreferTextless);
    static constexpr const char* kColl[]{"SkipExisting", "Overwrite", "AppendIndex"};
    ImGui::InputText("Save Dir##Art", state.artSaveDir.data(), state.artSaveDir.size());
    ImGui::Combo("Collision##Art", &state.artCollisionIdx, kColl, 3);
    if (state.artPreviewTexId != 0U) {
        const float dispW{120.0F};
        const float aspect{(state.artPreviewW > 0U)
                               ? (static_cast<float>(state.artPreviewH) /
                                  static_cast<float>(state.artPreviewW))
                               : 1.5F};
#if IMGUI_VERSION_NUM >= 19140
        const ImTextureID texId{static_cast<ImTextureID>(state.artPreviewTexId)};
#else
        const ImTextureID texId{
            reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(state.artPreviewTexId))};
#endif
        ImGui::Image(texId, ImVec2{dispW, dispW * aspect});
    }

    ArtworkFilter filt{};
    filt.filterByKind = (state.artKindFilterIdx > 0);
    filt.kind = artFilterKind(state.artKindFilterIdx);
    filt.language = state.artFilterLang.data();
    filt.textlessOnly = state.artTextlessOnly;
    filt.preferTextless = state.artPreferTextless;
    filt.minWidth = static_cast<std::uint32_t>(state.artMinWidth);
    filt.minHeight = static_cast<std::uint32_t>(state.artMinHeight);
    const auto filtered{filterArtwork(state.artResults, filt)};

    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable};
    if (ImGui::BeginTable("ArtworkTable", 6, kFlags, ImVec2{0.0F, 0.0F})) {
        ImGui::TableSetupColumn("Kind");
        ImGui::TableSetupColumn("Lang");
        ImGui::TableSetupColumn("Size");
        ImGui::TableSetupColumn("Likes");
        ImGui::TableSetupColumn("URL");
        ImGui::TableSetupColumn("Action");
        ImGui::TableHeadersRow();
        for (std::size_t i{0U}; i < filtered.size(); ++i) {
            const tfm::scraper::ArtworkCandidate& c{filtered[i]};
            const std::string_view kl{artworkKindLabel(c.kind)};
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%.*s", static_cast<int>(kl.size()), kl.data());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(c.language.empty() ? "-" : c.language.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%ux%u",
                        static_cast<unsigned int>(c.width),
                        static_cast<unsigned int>(c.height));
            ImGui::TableNextColumn();
            ImGui::Text("%u", static_cast<unsigned int>(c.likes));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(c.url.c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Copy URL")) {
                ImGui::SetClipboardText(c.url.c_str());
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Save")) {
                CapTabAction a{CapActionKind::ArtworkSave, artKindFromIdx(state.artMediaKindIdx)};
                a.url = c.url;
                a.index = i;
                actions.push_back(std::move(a));
            }
#ifdef TFM_HAS_STB_IMAGE
            ImGui::SameLine();
            if (ImGui::SmallButton("Preview")) {
                CapTabAction a{CapActionKind::ArtworkPreview};
                a.url = c.previewUrl.empty() ? c.url : c.previewUrl;
                a.index = i;
                actions.push_back(std::move(a));
            }
#endif
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void drawSubtitlesTab(CapTabsState& state, std::vector<CapTabAction>& actions) {
    static constexpr const char* kModes[]{"HashThenName", "HashOnly", "NameOnly"};
    static constexpr const char* kHi[]{"Include", "Exclude", "Only"};
    static constexpr const char* kEnc[]{
        "Auto", "UTF-8", "UTF-16", "CP1253", "CP1251", "CP1250", "CP1256", "CP1252"};

    ImGui::InputText("Video Path##Sub", state.subVideoPath.data(), state.subVideoPath.size());
    ImGui::SameLine();
    if (ImGui::Button("Compute Hash")) {
        actions.push_back(CapTabAction{CapActionKind::SubComputeHash});
    }
    ImGui::InputText("Movie Hash##Sub", state.subHash.data(), state.subHash.size());
    ImGui::InputText("Title##Sub", state.subTitle.data(), state.subTitle.size());
    ImGui::InputText("Year##Sub", state.subYear.data(), state.subYear.size());
    ImGui::InputInt("Season##Sub", &state.subSeason);
    ImGui::InputInt("Episode##Sub", &state.subEpisode);
    ImGui::InputText("Languages##Sub", state.subLangs.data(), state.subLangs.size());
    ImGui::Combo("Mode##Sub", &state.subSearchModeIdx, kModes, 3);
    ImGui::Combo("HI Policy##Sub", &state.subHiPolicyIdx, kHi, 3);
    ImGui::Combo("Encoding##Sub", &state.subEncodingIdx, kEnc, 8);
    if (ImGui::Button("Search Subtitles")) {
        actions.push_back(CapTabAction{CapActionKind::SubSearch});
    }
    if (state.subQuota.has_value()) {
        ImGui::SameLine();
        ImGui::Text("Quota remaining: %u",
                    static_cast<unsigned int>(state.subQuota->remaining));
    }

    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable};
    if (ImGui::BeginTable("SubTable", 6, kFlags, ImVec2{0.0F, 120.0F})) {
        ImGui::TableSetupColumn("Release");
        ImGui::TableSetupColumn("Lang");
        ImGui::TableSetupColumn("Fmt");
        ImGui::TableSetupColumn("Hash");
        ImGui::TableSetupColumn("DL");
        ImGui::TableSetupColumn("Action");
        ImGui::TableHeadersRow();
        for (std::size_t i{0U}; i < state.subResults.size(); ++i) {
            const tfm::scraper::SubtitleResult& s{state.subResults[i]};
            const std::string_view langStr{s.language.view()};
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(s.releaseName.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.*s", static_cast<int>(langStr.size()), langStr.data());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(s.format.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(s.hashMatched ? "Yes" : "-");
            ImGui::TableNextColumn();
            ImGui::Text("%u", static_cast<unsigned int>(s.downloadCount));
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Download")) {
                CapTabAction a{CapActionKind::SubDownload};
                a.index = i;
                actions.push_back(std::move(a));
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (!state.subArchiveEntries.empty()) {
        std::vector<const char*> labels{};
        labels.reserve(state.subArchiveEntries.size());
        for (const auto& e : state.subArchiveEntries) {
            labels.push_back(e.name.c_str());
        }
        ImGui::Combo("Archive Entry##Sub",
                     &state.subArchiveEntryIdx,
                     labels.data(),
                     static_cast<int>(labels.size()));
        ImGui::SameLine();
        if (ImGui::Button("Extract Entry")) {
            CapTabAction a{CapActionKind::SubExtractArchive};
            a.index = static_cast<std::size_t>(
                (state.subArchiveEntryIdx < 0) ? 0 : state.subArchiveEntryIdx);
            actions.push_back(std::move(a));
        }
    }
    if (!state.subPlainText.empty()) {
        static constexpr const char* kSubColl[]{"SkipExisting", "Overwrite", "AppendIndex"};
        ImGui::InputText("Save Dir##Sub", state.subSaveDir.data(), state.subSaveDir.size());
        ImGui::Combo("Collision##Sub", &state.subCollisionIdx, kSubColl, 3);
        ImGui::Checkbox("Append .hi suffix##Sub", &state.subAppendHi);
        if (ImGui::Button("Save Subtitle")) {
            actions.push_back(CapTabAction{CapActionKind::SubSavePlain});
        }
    }
}

void drawTrailersTab(CapTabsState& state, std::vector<CapTabAction>& actions) {
    static constexpr const char* kKinds[]{"Movie", "TvShow"};
    ImGui::Combo("Kind##Trl", &state.trlMediaKindIdx, kKinds, 2);
    ImGui::InputText("External ID##Trl", state.trlExtId.data(), state.trlExtId.size());
    ImGui::InputText("Language##Trl", state.trlLang.data(), state.trlLang.size());
    ImGui::InputText("Save Dir (.strm)##Trl", state.trlSaveDir.data(), state.trlSaveDir.size());
    const tfm::scraper::ScraperMediaKind kind{metaKindFromIdx(state.trlMediaKindIdx)};
    if (ImGui::Button("Fetch Trailers")) {
        actions.push_back(CapTabAction{CapActionKind::TrailerFetch, kind, state.trlExtId.data()});
    }

    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable};
    if (ImGui::BeginTable("TrlTable", 5, kFlags, ImVec2{0.0F, 0.0F})) {
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Site");
        ImGui::TableSetupColumn("Quality");
        ImGui::TableSetupColumn("Official");
        ImGui::TableSetupColumn("Actions");
        ImGui::TableHeadersRow();
        for (std::size_t i{0U}; i < state.trlResults.size(); ++i) {
            const tfm::scraper::TrailerResult& t{state.trlResults[i]};
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(t.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(t.site.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(t.quality.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(t.official ? "Yes" : "-");
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Copy URL")) {
                ImGui::SetClipboardText(t.url.c_str());
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Save .strm")) {
                CapTabAction a{CapActionKind::TrailerSaveStrm, kind};
                a.title = t.name;
                a.url = t.url;
                actions.push_back(std::move(a));
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

} // namespace tfm::scraperui
