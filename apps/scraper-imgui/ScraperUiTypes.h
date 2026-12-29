/// @file ScraperUiTypes.h
/// @brief Pure C++17 view-model types and tab definitions for ScraperUiCore (zero Qt/ImGui).
#pragma once

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>

#include "CapTabsModel.h"
#include "ScraperDoctor.h"

namespace tfm::scraperui {

/// @enum ScraperUiTab
/// @brief Capability-driven tabs exposed by tfm-scraper-gui.
enum class ScraperUiTab : std::uint8_t {
    Config = 0U,
    Metadata,
    Music,
    Artwork,
    Subtitles,
    Trailers,
    PinsAndRetry,
    Doctor
};

/// @struct ScraperUiArgs
/// @brief Parsed startup flags for tfm-scraper-gui.
struct ScraperUiArgs final {
    std::string providerId{};    ///< Optional initial provider slug (--provider <slug>).
    std::string dataDir{};       ///< Optional config/cache directory (--data-dir <dir>).
    bool singleProvider{false};  ///< Hide provider sidebar when --single-provider is passed.
    bool offline{false};         ///< Force NullHttpClient when --offline is passed.
    bool showHelp{false};        ///< True when --help / -h is requested.
};

/// @struct WorkerTaskResult
/// @brief Generic completion record drained once per frame on the UI thread.
struct WorkerTaskResult final {
    std::uint64_t taskId{0U};
    bool ok{false};
    bool canceled{false};
    std::string summary{};
    std::optional<tfm::scraper::ProviderDiag> diag{}; ///< Optional probe result for Doctor table.
    std::optional<CapTaskPayload> capResult{};        ///< Optional capability-tab async payload.
};

/// @brief Maximum redacted log entries retained in the UI ring buffer.
inline constexpr std::size_t kMaxUiLogLines{256U};

} // namespace tfm::scraperui
