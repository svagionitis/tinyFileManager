/// @file ScraperConfigSchema.h
/// @brief Declarative per-provider configuration schema and typed option values.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

namespace tfm::scraper {

/// @enum ScraperOptionType
/// @brief Value type for a provider-specific configuration entry.
enum class ScraperOptionType : std::uint8_t {
    Text = 0U,      ///< Free-form UTF-8 string.
    Secret,         ///< Redacted credential (API key, PIN, password).
    Bool,           ///< Boolean toggle.
    Int,            ///< Signed 64-bit integer bounded by [minInt, maxInt] when minInt < maxInt.
    Select,         ///< Single string choice from choices[].
    MultiSelect,    ///< Deduplicated subset of choices[].
    SectionLabel    ///< UI/CLI grouping header only (never persisted).
};

/// @struct ScraperOptionValue
/// @brief Tagged value container for a single scraper option (zeroizes Secret on release).
struct ScraperOptionValue final {
    ScraperOptionType type{ScraperOptionType::Text};
    std::string textValue{};
    bool boolValue{false};
    std::int64_t intValue{0};
    std::vector<std::string> listValue{};

    /// @brief Default constructor.
    ScraperOptionValue() = default;

    /// @brief Copy constructor.
    ScraperOptionValue(const ScraperOptionValue& other) = default;

    /// @brief Move constructor (zeroizes Secret source buffer).
    ScraperOptionValue(ScraperOptionValue&& other) noexcept;

    /// @brief Copy assignment (zeroizes prior Secret value).
    ScraperOptionValue& operator=(const ScraperOptionValue& other);

    /// @brief Move assignment (zeroizes prior and moved-from Secret values).
    ScraperOptionValue& operator=(ScraperOptionValue&& other) noexcept;

    /// @brief Destructor (zeroizes textValue when type == Secret).
    ~ScraperOptionValue() noexcept;

    /// @brief Construct a Text value.
    [[nodiscard]] static ScraperOptionValue makeText(std::string value);

    /// @brief Construct a Secret value.
    [[nodiscard]] static ScraperOptionValue makeSecret(std::string value);

    /// @brief Construct a Bool value.
    [[nodiscard]] static ScraperOptionValue makeBool(bool value) noexcept;

    /// @brief Construct an Int value.
    [[nodiscard]] static ScraperOptionValue makeInt(std::int64_t value) noexcept;

    /// @brief Construct a Select value.
    [[nodiscard]] static ScraperOptionValue makeSelect(std::string value);

    /// @brief Construct a MultiSelect value.
    [[nodiscard]] static ScraperOptionValue makeList(std::vector<std::string> values);
};

/// @struct ScraperOptionDef
/// @brief Schema descriptor for one provider-specific configuration option.
struct ScraperOptionDef final {
    static constexpr std::size_t kMaxDefsPerProvider{64U};
    static constexpr std::size_t kMaxKeyLen{64U};
    static constexpr std::size_t kMaxChoices{128U};
    static constexpr std::size_t kMaxTextBytes{4096U};

    std::string key{};                  ///< Stable ASCII slug ([a-zA-Z0-9_.-], length 1..64).
    std::string label{};                ///< Concise UI display label.
    std::string description{};          ///< Short help text.
    ScraperOptionType type{ScraperOptionType::Text};
    ScraperOptionValue defaultValue{};
    std::vector<std::string> choices{}; ///< Allowed entries for Select / MultiSelect.
    std::int64_t minInt{0};             ///< Lower bound for Int (active when minInt < maxInt).
    std::int64_t maxInt{0};             ///< Upper bound for Int (active when minInt < maxInt).
    bool visible{true};                 ///< False hides internal/legacy options in UI.
};

/// @brief Check whether key is a valid ASCII option identifier ([a-zA-Z0-9_.-], 1..64).
/// @param[in] key Candidate option key.
/// @return True when valid (zero-heap, noexcept).
[[nodiscard]] bool isValidOptionKey(std::string_view key) noexcept;

/// @brief Validate a single option value against its schema definition.
/// @param[in] def Schema definition.
/// @param[in] value Candidate value to validate.
/// @return True if type, bounds, and choice constraints are satisfied.
[[nodiscard]] bool validateOptionVal(const ScraperOptionDef& def,
                                     const ScraperOptionValue& value) noexcept;

/// @brief Normalize a candidate value against def (dedups/filters MultiSelect; clamps Int).
/// @param[in] def Schema definition.
/// @param[in] input Raw candidate value.
/// @param[out] outValue Normalized value, or def.defaultValue if incompatible.
/// @return True if input was compatible (possibly normalized); false if fell back to default.
[[nodiscard]] bool normalizeOptVal(const ScraperOptionDef& def,
                                   const ScraperOptionValue& input,
                                   ScraperOptionValue& outValue);

/// @brief Validate an entire provider schema (key format, uniqueness, bounds, default validity).
/// @param[in] schema Provider option definitions.
/// @return True if schema is well-formed.
[[nodiscard]] bool validateSchema(const std::vector<ScraperOptionDef>& schema) noexcept;

} // namespace tfm::scraper
