/// @file ScraperUiArgs.h
/// @brief Command-line flag parser for tfm-scraper-gui (zero Qt, zero ImGui).
#pragma once

#include <string>
#include <vector>

#include "ScraperUiTypes.h"

namespace tfm::scraperui {

/// @brief Parse argv-style strings into ScraperUiArgs.
/// @param[in] args Raw arguments excluding argv[0].
/// @param[out] outArgs Populated args on success.
/// @param[out] outError Concise error message on failure.
/// @return True if all arguments are valid; false on unknown/missing/invalid flags.
[[nodiscard]] bool parseScraperUiArgs(const std::vector<std::string>& args,
                                      ScraperUiArgs& outArgs,
                                      std::string& outError);

} // namespace tfm::scraperui
