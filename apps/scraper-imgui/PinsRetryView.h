/// @file PinsRetryView.h
/// @brief ImGui 1.86-compatible viewer/manager for MatchPinStore and BatchRetryQueue.
#pragma once

#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include "BatchRetryQueue.h"
#include "MatchPinStore.h"

namespace tfm::scraperui {

/// @struct PinsRetryState
/// @brief Cached UI snapshots for the Pins & Retry tab.
struct PinsRetryState final {
    std::vector<std::pair<std::string, tfm::scraper::MatchPinEntry>> pinRows{};
    std::vector<tfm::scraper::RetryItem> retryRows{};
    std::int32_t maxAttempts{static_cast<std::int32_t>(
        tfm::scraper::BatchRetryQueue::kDefaultMaxAttempts)};
};

/// @enum PinsRetryActionKind
/// @brief User action emitted from drawPinsRetryTab().
enum class PinsRetryActionKind : std::uint8_t {
    None = 0U,
    PinsRefresh,
    PinUnpin,
    PinClearRej,
    RetryRefresh,
    RetryPrune,
    RetryRunDue,
    RetryRemoveOne,
    RetryClearAll
};

/// @struct PinsRetryAction
/// @brief Action descriptor carrying an optional target key string.
struct PinsRetryAction final {
    PinsRetryActionKind kind{PinsRetryActionKind::None};
    std::string key{};
};

/// @brief Render Match Pins & Rejections and Batch Retry Queue panels inside a TabItem.
void drawPinsRetryTab(PinsRetryState& state,
                      std::int64_t nowMs,
                      std::vector<PinsRetryAction>& actions);

} // namespace tfm::scraperui
