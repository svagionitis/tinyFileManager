/// @file ScraperConfigSchema.cpp
/// @brief Validation and normalization for declarative scraper configuration schemas.
#include "ScraperConfigSchema.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] constexpr bool isKeyChar(char ch) noexcept {
    const bool isLower{(ch >= 'a') && (ch <= 'z')};
    const bool isUpper{(ch >= 'A') && (ch <= 'Z')};
    const bool isDigit{(ch >= '0') && (ch <= '9')};
    const bool isPunct{(ch == '_') || (ch == '-') || (ch == '.')};
    return isLower || isUpper || isDigit || isPunct;
}

[[nodiscard]] bool containsChoice(const std::vector<std::string>& choices,
                                  std::string_view needle) noexcept {
    for (const std::string& choice : choices) {
        if (choice == needle) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool hasDuplicateChoice(const std::vector<std::string>& choices) noexcept {
    for (std::size_t i{0U}; i < choices.size(); ++i) {
        for (std::size_t j{i + 1U}; j < choices.size(); ++j) {
            if (choices[i] == choices[j]) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

ScraperOptionValue::ScraperOptionValue(ScraperOptionValue&& other) noexcept
    : type{other.type}
    , textValue{std::move(other.textValue)}
    , boolValue{other.boolValue}
    , intValue{other.intValue}
    , listValue{std::move(other.listValue)} {
    if (other.type == ScraperOptionType::Secret) {
        secureZeroStr(other.textValue);
    }
}

ScraperOptionValue& ScraperOptionValue::operator=(const ScraperOptionValue& other) {
    if (this != &other) {
        if (type == ScraperOptionType::Secret) {
            secureZeroStr(textValue);
        }
        type = other.type;
        textValue = other.textValue;
        boolValue = other.boolValue;
        intValue = other.intValue;
        listValue = other.listValue;
    }
    return *this;
}

ScraperOptionValue& ScraperOptionValue::operator=(ScraperOptionValue&& other) noexcept {
    if (this != &other) {
        if (type == ScraperOptionType::Secret) {
            secureZeroStr(textValue);
        }
        const ScraperOptionType otherType{other.type};
        type = otherType;
        textValue = std::move(other.textValue);
        boolValue = other.boolValue;
        intValue = other.intValue;
        listValue = std::move(other.listValue);
        if (otherType == ScraperOptionType::Secret) {
            secureZeroStr(other.textValue);
        }
    }
    return *this;
}

ScraperOptionValue::~ScraperOptionValue() noexcept {
    if (type == ScraperOptionType::Secret) {
        secureZeroStr(textValue);
    }
}

ScraperOptionValue ScraperOptionValue::makeText(std::string value) {
    ScraperOptionValue out{};
    out.type = ScraperOptionType::Text;
    out.textValue = std::move(value);
    return out;
}

ScraperOptionValue ScraperOptionValue::makeSecret(std::string value) {
    ScraperOptionValue out{};
    out.type = ScraperOptionType::Secret;
    out.textValue = std::move(value);
    return out;
}

ScraperOptionValue ScraperOptionValue::makeBool(bool value) noexcept {
    ScraperOptionValue out{};
    out.type = ScraperOptionType::Bool;
    out.boolValue = value;
    return out;
}

ScraperOptionValue ScraperOptionValue::makeInt(std::int64_t value) noexcept {
    ScraperOptionValue out{};
    out.type = ScraperOptionType::Int;
    out.intValue = value;
    return out;
}

ScraperOptionValue ScraperOptionValue::makeSelect(std::string value) {
    ScraperOptionValue out{};
    out.type = ScraperOptionType::Select;
    out.textValue = std::move(value);
    return out;
}

ScraperOptionValue ScraperOptionValue::makeList(std::vector<std::string> values) {
    ScraperOptionValue out{};
    out.type = ScraperOptionType::MultiSelect;
    out.listValue = std::move(values);
    return out;
}

bool isValidOptionKey(std::string_view key) noexcept {
    if (key.empty() || (key.size() > ScraperOptionDef::kMaxKeyLen)) {
        return false;
    }
    for (const char ch : key) {
        if (!isKeyChar(ch)) {
            return false;
        }
    }
    return true;
}

bool validateOptionVal(const ScraperOptionDef& def,
                       const ScraperOptionValue& value) noexcept {
    if (def.type == ScraperOptionType::SectionLabel) {
        return value.type == ScraperOptionType::SectionLabel;
    }
    if (value.type != def.type) {
        return false;
    }

    switch (def.type) {
        case ScraperOptionType::Text:
        case ScraperOptionType::Secret:
            return value.textValue.size() <= ScraperOptionDef::kMaxTextBytes;

        case ScraperOptionType::Bool:
            return true;

        case ScraperOptionType::Int:
            if (def.minInt < def.maxInt) {
                return (value.intValue >= def.minInt) && (value.intValue <= def.maxInt);
            }
            return true;

        case ScraperOptionType::Select:
            if (def.choices.empty() || (value.textValue.size() > ScraperOptionDef::kMaxTextBytes)) {
                return false;
            }
            return containsChoice(def.choices, value.textValue);

        case ScraperOptionType::MultiSelect:
            if (value.listValue.size() > ScraperOptionDef::kMaxChoices) {
                return false;
            }
            for (const std::string& item : value.listValue) {
                if (!containsChoice(def.choices, item)) {
                    return false;
                }
            }
            return true;

        case ScraperOptionType::SectionLabel:
            return true;
    }
    return false;
}

bool normalizeOptVal(const ScraperOptionDef& def,
                     const ScraperOptionValue& input,
                     ScraperOptionValue& outValue) {
    if (input.type != def.type) {
        outValue = def.defaultValue;
        return false;
    }

    switch (def.type) {
        case ScraperOptionType::Text:
        case ScraperOptionType::Secret:
            if (input.textValue.size() > ScraperOptionDef::kMaxTextBytes) {
                outValue = def.defaultValue;
                return false;
            }
            outValue = input;
            return true;

        case ScraperOptionType::Bool:
            outValue = input;
            return true;

        case ScraperOptionType::Int: {
            outValue = input;
            if (def.minInt < def.maxInt) {
                outValue.intValue = std::clamp(outValue.intValue, def.minInt, def.maxInt);
                return outValue.intValue == input.intValue;
            }
            return true;
        }

        case ScraperOptionType::Select:
            if (!containsChoice(def.choices, input.textValue)) {
                outValue = def.defaultValue;
                return false;
            }
            outValue = input;
            return true;

        case ScraperOptionType::MultiSelect: {
            outValue = ScraperOptionValue{};
            outValue.type = ScraperOptionType::MultiSelect;
            bool modified{false};
            for (const std::string& item : input.listValue) {
                if (!containsChoice(def.choices, item)) {
                    modified = true;
                    continue;
                }
                if (containsChoice(outValue.listValue, item)) {
                    modified = true;
                    continue;
                }
                if (outValue.listValue.size() >= ScraperOptionDef::kMaxChoices) {
                    modified = true;
                    break;
                }
                outValue.listValue.push_back(item);
            }
            return !modified;
        }

        case ScraperOptionType::SectionLabel:
            outValue = def.defaultValue;
            return true;
    }
    outValue = def.defaultValue;
    return false;
}

bool validateSchema(const std::vector<ScraperOptionDef>& schema) noexcept {
    if (schema.size() > ScraperOptionDef::kMaxDefsPerProvider) {
        return false;
    }

    for (std::size_t i{0U}; i < schema.size(); ++i) {
        const ScraperOptionDef& def{schema[i]};
        if (!isValidOptionKey(def.key)) {
            return false;
        }
        for (std::size_t j{i + 1U}; j < schema.size(); ++j) {
            if (def.key == schema[j].key) {
                return false;
            }
        }
        if (def.type == ScraperOptionType::SectionLabel) {
            continue;
        }
        if (def.type == ScraperOptionType::Int && (def.minInt > def.maxInt)) {
            return false;
        }
        if ((def.type == ScraperOptionType::Select) ||
            (def.type == ScraperOptionType::MultiSelect)) {
            if (def.choices.empty() || (def.choices.size() > ScraperOptionDef::kMaxChoices)) {
                return false;
            }
            if (hasDuplicateChoice(def.choices)) {
                return false;
            }
        }
        if (!validateOptionVal(def, def.defaultValue)) {
            return false;
        }
    }
    return true;
}

} // namespace tfm::scraper
