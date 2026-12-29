/// @file DoctorView.h
/// @brief Sortable multi-provider ScraperDoctor table view for tfm-scraper-gui.
#pragma once

#include <cstddef>

#include <vector>

#include "ScraperDoctor.h"

namespace tfm::scraperui {

/// @struct DoctorState
/// @brief Mutable row list storing the latest redacted ProviderDiag per provider.
struct DoctorState final {
    std::vector<tfm::scraper::ProviderDiag> rows{};

    /// @brief Insert or update the diagnostic row matching diag.providerId.
    void upsert(tfm::scraper::ProviderDiag diag);

    /// @brief Remove all diagnostic rows.
    void clear();
};

/// @struct DoctorActions
/// @brief Out-flags set by drawDoctorPanel() when the user clicks toolbar buttons.
struct DoctorActions final {
    bool checkActive{false};
    bool checkAll{false};
    bool cancelAll{false};
    bool clearTable{false};
};

/// @brief Render the Doctor toolbar, health summary, and sortable ImGui table.
/// @param[in,out] state Diagnostic row state (sorted in-place when sort specs change).
/// @param[in] totalProviders Total number of registered providers.
/// @param[in] height Panel height passed to ImGui::BeginTable().
/// @return Action flags triggered during this frame.
[[nodiscard]] DoctorActions drawDoctorPanel(DoctorState& state,
                                            std::size_t totalProviders,
                                            float height);

} // namespace tfm::scraperui
