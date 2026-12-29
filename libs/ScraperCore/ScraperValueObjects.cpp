/// @file ScraperValueObjects.cpp
/// @brief Implementation of ScraperId, LanguageCode, MatchScore, and ApiKey.
#include "ScraperValueObjects.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "AsciiUtils.h"

namespace tfm::scraper {

ScraperId::ScraperId(std::string id) noexcept : id_{std::move(id)} {}

std::optional<ScraperId> ScraperId::create(std::string_view slug) {
    if (slug.empty() || slug.size() > kMaxLen) {
        return std::nullopt;
    }

    for (char ch : slug) {
        const bool isLower{(ch >= 'a') && (ch <= 'z')};
        const bool isDigit{tfm::file::isAsciiDigit(ch)};
        const bool isPunct{(ch == '_') || (ch == '-')};
        if (!isLower && !isDigit && !isPunct) {
            return std::nullopt;
        }
    }

    return ScraperId{std::string{slug}};
}

std::optional<LanguageCode> LanguageCode::create(std::string_view code) noexcept {
    if (code.size() != 2U) {
        return std::nullopt;
    }
    if (!tfm::file::isAsciiAlpha(code[0]) || !tfm::file::isAsciiAlpha(code[1])) {
        return std::nullopt;
    }
    return LanguageCode{tfm::file::toLowerAscii(code[0]), tfm::file::toLowerAscii(code[1])};
}

LanguageCode LanguageCode::english() noexcept {
    return LanguageCode{'e', 'n'};
}

bool LanguageCode::operator==(const LanguageCode& other) const noexcept {
    return (code_[0] == other.code_[0]) && (code_[1] == other.code_[1]);
}

std::optional<MatchScore> MatchScore::create(float score) noexcept {
    if (!std::isfinite(score)) {
        return std::nullopt;
    }
    if (score < 0.0F || score > 1.0F) {
        return std::nullopt;
    }
    return MatchScore{score};
}

void secureZero(void* buf, std::size_t len) noexcept {
    if ((buf == nullptr) || (len == 0U)) {
        return;
    }
    volatile std::uint8_t* ptr{static_cast<volatile std::uint8_t*>(buf)};
    for (std::size_t i{0U}; i < len; ++i) {
        ptr[i] = 0U;
    }
}

void secureZeroStr(std::string& secret) noexcept {
    if (!secret.empty()) {
        secureZero(secret.data(), secret.size());
        secret.clear();
    }
}

ApiKey::ApiKey(std::string secret) noexcept : secret_{std::move(secret)} {}

ApiKey::ApiKey(ApiKey&& other) noexcept : secret_{std::move(other.secret_)} {
    secureZeroStr(other.secret_);
}

ApiKey& ApiKey::operator=(const ApiKey& other) {
    if (this != &other) {
        secureZeroStr(secret_);
        secret_ = other.secret_;
    }
    return *this;
}

ApiKey& ApiKey::operator=(ApiKey&& other) noexcept {
    if (this != &other) {
        secureZeroStr(secret_);
        secret_ = std::move(other.secret_);
        secureZeroStr(other.secret_);
    }
    return *this;
}

ApiKey::~ApiKey() noexcept {
    secureZeroStr(secret_);
}

std::string_view ApiKey::redacted() const noexcept {
    return secret_.empty() ? "<EMPTY>" : "<REDACTED>";
}

} // namespace tfm::scraper
