/// @file SchemaFormModel.cpp
/// @brief Implementation of SchemaFormModel with Secret zeroization and validation.
#include "SchemaFormModel.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ScraperValueObjects.h"

namespace tfm::scraperui {

SchemaFormModel::~SchemaFormModel() noexcept {
    clearSecrets();
}

void SchemaFormModel::clearSecrets() noexcept {
    tfm::scraper::secureZeroStr(apiKey_);
    for (SchemaFormRow& row : rows_) {
        if (row.def.type == tfm::scraper::ScraperOptionType::Secret) {
            row.value = tfm::scraper::ScraperOptionValue::makeSecret({});
        }
    }
}

void SchemaFormModel::load(std::string_view providerId,
                           const std::vector<tfm::scraper::ScraperOptionDef>& schema,
                           const tfm::scraper::ScraperConfig& cfg,
                           std::string_view defaultBaseUrl) {
    clearSecrets();
    providerId_.assign(providerId);
    defaultBaseUrl_.assign(defaultBaseUrl);
    apiKey_.assign(cfg.apiKey.raw());
    baseUrl_ = cfg.baseUrl;
    allowPrivate_ = cfg.allowPrivateBaseUrl;
    timeoutMs_ = cfg.timeoutMs;
    rows_.clear();
    rows_.reserve(schema.size());

    for (const auto& def : schema) {
        if (rows_.size() >= tfm::scraper::ScraperOptionDef::kMaxDefsPerProvider) {
            break;
        }
        SchemaFormRow row{};
        row.def = def;
        row.value = def.defaultValue;
        const auto it{cfg.options.find(def.key)};
        if (it != cfg.options.end()) {
            tfm::scraper::ScraperOptionValue norm{};
            (void)tfm::scraper::normalizeOptVal(def, it->second, norm);
            row.value = std::move(norm);
        }
        rows_.push_back(std::move(row));
    }
    dirty_ = false;
}

tfm::scraper::ScraperConfig SchemaFormModel::toConfig() const {
    tfm::scraper::ScraperConfig cfg{};
    cfg.providerId = providerId_;
    cfg.apiKey = tfm::scraper::ApiKey{apiKey_};
    cfg.baseUrl = (baseUrl_ == defaultBaseUrl_) ? std::string{} : baseUrl_;
    cfg.allowPrivateBaseUrl = allowPrivate_;
    cfg.timeoutMs = timeoutMs_;

    for (const SchemaFormRow& row : rows_) {
        if (row.def.type == tfm::scraper::ScraperOptionType::SectionLabel) {
            continue;
        }
        tfm::scraper::ScraperOptionValue norm{};
        if (tfm::scraper::normalizeOptVal(row.def, row.value, norm)) {
            cfg.options[row.def.key] = std::move(norm);
        } else {
            cfg.options[row.def.key] = row.def.defaultValue;
        }
    }
    return cfg;
}

void SchemaFormModel::resetToDefaults() {
    clearSecrets();
    baseUrl_.clear();
    allowPrivate_ = false;
    timeoutMs_ = 10000U;
    for (SchemaFormRow& row : rows_) {
        row.value = row.def.defaultValue;
    }
    dirty_ = true;
}

void SchemaFormModel::setApiKey(std::string_view key) {
    tfm::scraper::secureZeroStr(apiKey_);
    apiKey_.assign(key);
    dirty_ = true;
}

void SchemaFormModel::setBaseUrl(std::string_view url) {
    baseUrl_.assign(url);
    dirty_ = true;
}

void SchemaFormModel::setAllowPrivate(bool allow) noexcept {
    allowPrivate_ = allow;
    dirty_ = true;
}

void SchemaFormModel::setTimeoutMs(std::uint32_t ms) noexcept {
    constexpr std::uint32_t kMinMs{500U};
    constexpr std::uint32_t kMaxMs{120000U};
    if (ms < kMinMs) {
        timeoutMs_ = kMinMs;
    } else if (ms > kMaxMs) {
        timeoutMs_ = kMaxMs;
    } else {
        timeoutMs_ = ms;
    }
    dirty_ = true;
}

bool SchemaFormModel::setRowValue(std::string_view key,
                                  const tfm::scraper::ScraperOptionValue& val) {
    for (SchemaFormRow& row : rows_) {
        if (row.def.key != key) {
            continue;
        }
        if (row.def.type == tfm::scraper::ScraperOptionType::SectionLabel ||
            val.type != row.def.type) {
            return false;
        }
        tfm::scraper::ScraperOptionValue norm{};
        (void)tfm::scraper::normalizeOptVal(row.def, val, norm);
        row.value = std::move(norm);
        dirty_ = true;
        return true;
    }
    return false;
}

} // namespace tfm::scraperui
