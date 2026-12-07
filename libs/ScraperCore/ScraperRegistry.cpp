/// @file ScraperRegistry.cpp
/// @brief Implementation of ScraperRegistry.
#include "ScraperRegistry.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "IScraper.h"

namespace tfm::scraper {

bool ScraperRegistry::registerProvider(std::shared_ptr<IScraperProvider> provider) {
    if (!provider) {
        return false;
    }
    const std::string key{provider->id().str()};
    providers_[key] = std::move(provider);
    return true;
}

std::shared_ptr<IScraperProvider> ScraperRegistry::findById(std::string_view id) const {
    const auto it{providers_.find(id)};
    if (it == providers_.end()) {
        return nullptr;
    }
    return it->second;
}

std::vector<std::shared_ptr<IScraperProvider>> ScraperRegistry::listAll() const {
    std::vector<std::shared_ptr<IScraperProvider>> out{};
    out.reserve(providers_.size());
    for (const auto& kv : providers_) {
        out.push_back(kv.second);
    }
    return out;
}

} // namespace tfm::scraper
