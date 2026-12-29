/// @file DoctorView.cpp
/// @brief ImGui 1.86-compatible sortable table implementation for ScraperDoctor results.
#include "DoctorView.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <imgui.h>

namespace tfm::scraperui {

namespace {

ImVec4 statusColor(tfm::scraper::ProviderHealth status) noexcept {
    switch (status) {
        case tfm::scraper::ProviderHealth::Ok:
            return ImVec4{0.35F, 0.85F, 0.45F, 1.0F};
        case tfm::scraper::ProviderHealth::Unconfigured:
            return ImVec4{0.65F, 0.65F, 0.70F, 1.0F};
        case tfm::scraper::ProviderHealth::RateLimited:
        case tfm::scraper::ProviderHealth::CircuitOpen:
            return ImVec4{0.95F, 0.75F, 0.25F, 1.0F};
        case tfm::scraper::ProviderHealth::AuthFailed:
        case tfm::scraper::ProviderHealth::BlockedUrl:
        case tfm::scraper::ProviderHealth::Unreachable:
        case tfm::scraper::ProviderHealth::NoHttpClient:
        default:
            return ImVec4{0.95F, 0.35F, 0.35F, 1.0F};
    }
}

void sortRows(std::vector<tfm::scraper::ProviderDiag>& rows,
              const ImGuiTableSortSpecs* specs) {
    if ((specs == nullptr) || (specs->SpecsCount == 0) || (rows.size() < 2U)) {
        return;
    }
    const ImGuiTableColumnSortSpecs& spec{specs->Specs[0]};
    const bool asc{spec.SortDirection == ImGuiSortDirection_Ascending};
    auto less{[&](const tfm::scraper::ProviderDiag& a,
                  const tfm::scraper::ProviderDiag& b) -> bool {
        switch (spec.ColumnIndex) {
            case 0:
                return a.providerId < b.providerId;
            case 1:
                return tfm::scraper::healthLabel(a.status) <
                       tfm::scraper::healthLabel(b.status);
            case 2:
                return a.httpStatus < b.httpStatus;
            case 3:
                return a.latencyMs < b.latencyMs;
            case 4:
                return a.quotaRemaining.value_or(0U) < b.quotaRemaining.value_or(0U);
            case 5:
            default:
                return a.detail < b.detail;
        }
    }};
    std::stable_sort(rows.begin(),
                     rows.end(),
                     [&](const tfm::scraper::ProviderDiag& a,
                         const tfm::scraper::ProviderDiag& b) -> bool {
                         return asc ? less(a, b) : less(b, a);
                     });
}

} // namespace

void DoctorState::upsert(tfm::scraper::ProviderDiag diag) {
    for (tfm::scraper::ProviderDiag& existing : rows) {
        if (existing.providerId == diag.providerId) {
            existing = std::move(diag);
            return;
        }
    }
    rows.push_back(std::move(diag));
}

void DoctorState::clear() {
    rows.clear();
}

DoctorActions drawDoctorPanel(DoctorState& state,
                              std::size_t totalProviders,
                              float height) {
    DoctorActions actions{};
    std::size_t okCount{0U};
    std::size_t uncfgCount{0U};
    std::size_t issueCount{0U};
    for (const tfm::scraper::ProviderDiag& row : state.rows) {
        if (row.status == tfm::scraper::ProviderHealth::Ok) {
            ++okCount;
        } else if (row.status == tfm::scraper::ProviderHealth::Unconfigured) {
            ++uncfgCount;
        } else {
            ++issueCount;
        }
    }

    if (ImGui::Button("Check Active")) {
        actions.checkActive = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Check All")) {
        actions.checkAll = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        actions.cancelAll = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Table")) {
        actions.clearTable = true;
    }
    ImGui::SameLine();
    ImGui::Text("Checked: %zu / %zu  |  Ok: %zu  |  Unconfigured: %zu  |  Issues: %zu",
                state.rows.size(),
                totalProviders,
                okCount,
                uncfgCount,
                issueCount);

    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg |
                                     ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY |
                                     ImGuiTableFlags_Resizable};
    if (!ImGui::BeginTable("DoctorTable", 6, kFlags, ImVec2{0.0F, height})) {
        return actions;
    }

    ImGui::TableSetupColumn("Provider", ImGuiTableColumnFlags_DefaultSort);
    ImGui::TableSetupColumn("Status");
    ImGui::TableSetupColumn("HTTP");
    ImGui::TableSetupColumn("Latency (ms)");
    ImGui::TableSetupColumn("Quota");
    ImGui::TableSetupColumn("Detail");
    ImGui::TableHeadersRow();

    if (ImGuiTableSortSpecs* specs{ImGui::TableGetSortSpecs()}) {
        if (specs->SpecsDirty) {
            sortRows(state.rows, specs);
            specs->SpecsDirty = false;
        }
    }

    for (const tfm::scraper::ProviderDiag& row : state.rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.providerId.c_str());

        ImGui::TableNextColumn();
        const std::string_view label{tfm::scraper::healthLabel(row.status)};
        ImGui::TextColored(statusColor(row.status), "%.*s",
                           static_cast<int>(label.size()),
                           label.data());

        ImGui::TableNextColumn();
        if (row.httpStatus > 0U) {
            ImGui::Text("%u", static_cast<unsigned int>(row.httpStatus));
        } else {
            ImGui::TextUnformatted("-");
        }

        ImGui::TableNextColumn();
        ImGui::Text("%u", static_cast<unsigned int>(row.latencyMs));

        ImGui::TableNextColumn();
        if (row.quotaRemaining.has_value()) {
            ImGui::Text("%u", static_cast<unsigned int>(*row.quotaRemaining));
        } else {
            ImGui::TextUnformatted("-");
        }

        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.detail.c_str());
    }

    ImGui::EndTable();
    return actions;
}

} // namespace tfm::scraperui
