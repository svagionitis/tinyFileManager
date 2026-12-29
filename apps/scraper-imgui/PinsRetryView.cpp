/// @file PinsRetryView.cpp
/// @brief ImGui 1.86-compatible implementation of the Pins & Retry Queue tab.
#include "PinsRetryView.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <imgui.h>

namespace tfm::scraperui {

namespace {

std::string_view scraperErrLabel(tfm::scraper::ScraperError err) noexcept {
    switch (err) {
        case tfm::scraper::ScraperError::Ok:
            return "ok";
        case tfm::scraper::ScraperError::NetworkError:
            return "network";
        case tfm::scraper::ScraperError::RateLimited:
            return "rate_limited";
        case tfm::scraper::ScraperError::Unauthorized:
            return "unauthorized";
        case tfm::scraper::ScraperError::NotFound:
            return "not_found";
        case tfm::scraper::ScraperError::ParseError:
            return "parse_error";
        case tfm::scraper::ScraperError::InvalidConfig:
            return "invalid_config";
        case tfm::scraper::ScraperError::Canceled:
            return "canceled";
        case tfm::scraper::ScraperError::NotSupported:
            return "not_supported";
        default:
            return "unknown";
    }
}

std::string joinRejections(const std::vector<std::string>& items) {
    std::string out{};
    for (std::size_t i{0U}; i < items.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.append(items[i]);
    }
    return out;
}

} // namespace

void drawPinsRetryTab(PinsRetryState& state,
                      std::int64_t nowMs,
                      std::vector<PinsRetryAction>& actions) {
    ImGui::TextUnformatted("Match Pins & Rejections");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh##Pins")) {
        actions.push_back(PinsRetryAction{PinsRetryActionKind::PinsRefresh, {}});
    }

    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable};
    if (ImGui::BeginTable("PinsTable", 5, kFlags, ImVec2{0.0F, 140.0F})) {
        ImGui::TableSetupColumn("Key");
        ImGui::TableSetupColumn("Provider");
        ImGui::TableSetupColumn("Pinned ID");
        ImGui::TableSetupColumn("Rejections");
        ImGui::TableSetupColumn("Actions");
        ImGui::TableHeadersRow();

        for (std::size_t i{0U}; i < state.pinRows.size(); ++i) {
            const std::string& key{state.pinRows[i].first};
            const tfm::scraper::MatchPinEntry& entry{state.pinRows[i].second};
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(key.c_str());

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(
                entry.pinnedProvider.empty() ? "-" : entry.pinnedProvider.c_str());

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(
                entry.pinnedId.has_value() ? entry.pinnedId->id.c_str() : "-");

            ImGui::TableNextColumn();
            ImGui::Text("%zu", entry.rejectedKeys.size());
            if (!entry.rejectedKeys.empty() && ImGui::IsItemHovered()) {
                const std::string tip{joinRejections(entry.rejectedKeys)};
                ImGui::SetTooltip("%s", tip.c_str());
            }

            ImGui::TableNextColumn();
            if (entry.pinnedId.has_value()) {
                if (ImGui::SmallButton("Unpin")) {
                    actions.push_back(PinsRetryAction{PinsRetryActionKind::PinUnpin, key});
                }
                ImGui::SameLine();
            }
            if (!entry.rejectedKeys.empty()) {
                if (ImGui::SmallButton("Clear Rej")) {
                    actions.push_back(PinsRetryAction{PinsRetryActionKind::PinClearRej, key});
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("Batch Retry Queue");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh##Retry")) {
        actions.push_back(PinsRetryAction{PinsRetryActionKind::RetryRefresh, {}});
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90.0F);
    ImGui::InputInt("Max Attempts", &state.maxAttempts);
    if (state.maxAttempts < 1) {
        state.maxAttempts = 1;
    } else if (state.maxAttempts > 50) {
        state.maxAttempts = 50;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Prune Exhausted")) {
        actions.push_back(PinsRetryAction{PinsRetryActionKind::RetryPrune, {}});
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Retry Due")) {
        actions.push_back(PinsRetryAction{PinsRetryActionKind::RetryRunDue, {}});
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear Queue")) {
        actions.push_back(PinsRetryAction{PinsRetryActionKind::RetryClearAll, {}});
    }

    if (ImGui::BeginTable("RetryTable", 6, kFlags, ImVec2{0.0F, 0.0F})) {
        ImGui::TableSetupColumn("Item Key");
        ImGui::TableSetupColumn("Provider");
        ImGui::TableSetupColumn("Attempts");
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupColumn("Last Error");
        ImGui::TableSetupColumn("Action");
        ImGui::TableHeadersRow();

        for (std::size_t i{0U}; i < state.retryRows.size(); ++i) {
            const tfm::scraper::RetryItem& item{state.retryRows[i]};
            ImGui::PushID(static_cast<int>(10000U + i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.itemKey.c_str());

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.providerId.c_str());

            ImGui::TableNextColumn();
            ImGui::Text("%u", static_cast<unsigned int>(item.attempts));

            ImGui::TableNextColumn();
            if (item.nextRetryAtMs <= nowMs) {
                ImGui::TextColored(ImVec4{0.95F, 0.75F, 0.25F, 1.0F}, "Due");
            } else {
                const std::int64_t waitSec{(item.nextRetryAtMs - nowMs + 999LL) / 1000LL};
                ImGui::TextDisabled("Backoff (+%llds)", static_cast<long long>(waitSec));
            }

            ImGui::TableNextColumn();
            const std::string_view errLbl{scraperErrLabel(item.lastError)};
            ImGui::Text("%.*s", static_cast<int>(errLbl.size()), errLbl.data());

            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Drop")) {
                actions.push_back(
                    PinsRetryAction{PinsRetryActionKind::RetryRemoveOne, item.itemKey});
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

} // namespace tfm::scraperui
