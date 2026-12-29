/// @file ScraperUiArgs.cpp
/// @brief Implementation of parseScraperUiArgs().
#include "ScraperUiArgs.h"

#include <cstddef>

#include <string>
#include <string_view>
#include <vector>

#include "ScraperValueObjects.h"

namespace tfm::scraperui {

bool parseScraperUiArgs(const std::vector<std::string>& args,
                        ScraperUiArgs& outArgs,
                        std::string& outError) {
    outArgs = ScraperUiArgs{};
    outError.clear();

    for (std::size_t i{0U}; i < args.size(); ++i) {
        const std::string_view arg{args[i]};
        if ((arg == "--help") || (arg == "-h")) {
            outArgs.showHelp = true;
            return true;
        }
        if (arg == "--offline") {
            outArgs.offline = true;
            continue;
        }
        if (arg == "--single-provider") {
            outArgs.singleProvider = true;
            continue;
        }
        if (arg == "--provider") {
            if ((i + 1U) >= args.size()) {
                outError = "--provider requires a slug";
                return false;
            }
            const std::string_view slug{args[++i]};
            if (!tfm::scraper::ScraperId::create(slug).has_value()) {
                outError = "Invalid --provider slug";
                return false;
            }
            outArgs.providerId.assign(slug);
            continue;
        }
        if (arg == "--data-dir") {
            if ((i + 1U) >= args.size()) {
                outError = "--data-dir requires a directory path";
                return false;
            }
            const std::string_view dir{args[++i]};
            if (dir.empty() || (dir.find('\0') != std::string_view::npos)) {
                outError = "Invalid --data-dir path";
                return false;
            }
            outArgs.dataDir.assign(dir);
            continue;
        }
        outError = "Unknown argument: " + std::string{arg};
        return false;
    }

    if (outArgs.singleProvider && outArgs.providerId.empty()) {
        outError = "--single-provider requires --provider <slug>";
        return false;
    }
    return true;
}

} // namespace tfm::scraperui
