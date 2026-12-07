/// @file ScraperValueObjects.h
/// @brief Strongly-typed value objects for ScraperCore (ScraperId, LanguageCode, MatchScore, ApiKey).
#pragma once

#include <cstddef>

#include <optional>
#include <string>
#include <string_view>

namespace tfm::scraper {

/// @class ScraperId
/// @brief Validated lowercase ASCII scraper slug ([a-z0-9_-], length 1..32).
class ScraperId final {
public:
    static constexpr std::size_t kMaxLen{32U};

    /// @brief Validate and construct a ScraperId.
    /// @param[in] slug Candidate identifier (e.g. "tmdb", "trakt", "next_episode").
    /// @return Populated ScraperId on success; std::nullopt on invalid characters or length.
    [[nodiscard]] static std::optional<ScraperId> create(std::string_view slug);

    /// @brief Return identifier view.
    [[nodiscard]] std::string_view view() const noexcept { return id_; }

    /// @brief Return stored identifier string.
    [[nodiscard]] const std::string& str() const noexcept { return id_; }

    /// @brief Equality comparison.
    [[nodiscard]] bool operator==(const ScraperId& other) const noexcept { return id_ == other.id_; }

    /// @brief Ordering comparison.
    [[nodiscard]] bool operator<(const ScraperId& other) const noexcept { return id_ < other.id_; }

private:
    explicit ScraperId(std::string id) noexcept;

    std::string id_{};
};

/// @class LanguageCode
/// @brief Validated ISO 639-1 2-letter lowercase ASCII language code (e.g. "en", "de", "el").
class LanguageCode final {
public:
    /// @brief Validate and construct a LanguageCode.
    /// @param[in] code Two-letter ASCII language code (case-normalized to lowercase).
    /// @return Populated LanguageCode on success; std::nullopt otherwise.
    [[nodiscard]] static std::optional<LanguageCode> create(std::string_view code) noexcept;

    /// @brief Return default English ("en") LanguageCode.
    [[nodiscard]] static LanguageCode english() noexcept;

    /// @brief Return 2-letter lowercase ASCII view.
    [[nodiscard]] std::string_view view() const noexcept { return std::string_view{code_, 2U}; }

    /// @brief Equality comparison.
    [[nodiscard]] bool operator==(const LanguageCode& other) const noexcept;

private:
    constexpr LanguageCode(char a, char b) noexcept : code_{a, b, '\0'} {}

    char code_[3]{'e', 'n', '\0'};
};

/// @class MatchScore
/// @brief Strongly-typed finite search match confidence bounded in [0.0f, 1.0f].
class MatchScore final {
public:
    /// @brief Construct a MatchScore if finite and within [0.0f, 1.0f].
    /// @param[in] score Candidate confidence score.
    /// @return Populated MatchScore on success; std::nullopt on NaN, Inf, or out of bounds.
    [[nodiscard]] static std::optional<MatchScore> create(float score) noexcept;

    /// @brief Return validated confidence score.
    [[nodiscard]] constexpr float value() const noexcept { return score_; }

private:
    explicit constexpr MatchScore(float score) noexcept : score_{score} {}

    float score_{0.0F};
};

/// @class ApiKey
/// @brief Credential wrapper that redacts secrets from diagnostic output.
class ApiKey final {
public:
    /// @brief Construct an empty ApiKey.
    ApiKey() = default;

    /// @brief Construct an ApiKey holding a provider secret.
    /// @param[in] secret Raw API key or token.
    explicit ApiKey(std::string secret) noexcept;

    /// @brief Check whether no key has been configured.
    [[nodiscard]] bool empty() const noexcept { return secret_.empty(); }

    /// @brief Access raw secret strictly for outbound HTTP header/query construction.
    [[nodiscard]] std::string_view raw() const noexcept { return secret_; }

    /// @brief Return a safe redacted placeholder for logs and diagnostics.
    /// @return Always "<REDACTED>" if non-empty, or "<EMPTY>" if empty.
    [[nodiscard]] std::string_view redacted() const noexcept;

private:
    std::string secret_{};
};

} // namespace tfm::scraper
