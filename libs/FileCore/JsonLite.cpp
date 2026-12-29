/// @file JsonLite.cpp
/// @brief Implementation of bounded-depth RFC 8259 JsonLite parser.
#include "JsonLite.h"

#include <clocale>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::file {

namespace {

bool isJsonWs(char ch) noexcept {
    return (ch == ' ') || (ch == '\t') || (ch == '\r') || (ch == '\n');
}

void appendUtf8(std::uint32_t cp, std::string& out) {
    if (cp <= 0x7FU) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | ((cp >> 6U) & 0x1FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0xFFFFU) {
        out.push_back(static_cast<char>(0xE0U | ((cp >> 12U) & 0x0FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0x10FFFFU) {
        out.push_back(static_cast<char>(0xF0U | ((cp >> 18U) & 0x07U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

class JsonParser final {
public:
    explicit JsonParser(std::string_view src, std::size_t maxDepth) noexcept
        : src_{src}, maxDepth_{maxDepth} {}

    [[nodiscard]] JsonError parseRoot(JsonValue& outValue) {
        skipWs();
        if (pos_ >= src_.size()) {
            return JsonError::EmptyInput;
        }
        const JsonError err{parseValue(outValue, 1U)};
        if (err != JsonError::Ok) {
            return err;
        }
        skipWs();
        return (pos_ == src_.size()) ? JsonError::Ok : JsonError::MalformedSyntax;
    }

private:
    void skipWs() noexcept {
        while ((pos_ < src_.size()) && isJsonWs(src_[pos_])) {
            ++pos_;
        }
    }

    [[nodiscard]] bool matchLiteral(std::string_view lit) noexcept {
        if (lit.size() > (src_.size() - pos_)) {
            return false;
        }
        if (src_.substr(pos_, lit.size()) != lit) {
            return false;
        }
        pos_ += lit.size();
        return true;
    }

    [[nodiscard]] bool parseHex4(std::uint32_t& outVal) noexcept {
        if ((src_.size() - pos_) < 4U) {
            return false;
        }
        std::uint32_t acc{0U};
        for (std::size_t i{0U}; i < 4U; ++i) {
            std::uint8_t nib{0U};
            if (!parseHexNibble(src_[pos_ + i], nib)) {
                return false;
            }
            acc = (acc << 4U) | nib;
        }
        pos_ += 4U;
        outVal = acc;
        return true;
    }

    [[nodiscard]] JsonError parseString(std::string& outStr) {
        outStr.clear();
        if ((pos_ >= src_.size()) || (src_[pos_] != '"')) {
            return JsonError::MalformedSyntax;
        }
        ++pos_;

        while (pos_ < src_.size()) {
            const char ch{src_[pos_]};
            ++pos_;

            if (ch == '"') {
                return JsonError::Ok;
            }
            if (static_cast<std::uint8_t>(ch) < 0x20U) {
                return JsonError::MalformedSyntax;
            }
            if (ch != '\\') {
                outStr.push_back(ch);
                continue;
            }
            if (pos_ >= src_.size()) {
                return JsonError::MalformedSyntax;
            }

            const char esc{src_[pos_]};
            ++pos_;
            switch (esc) {
                case '"':
                    outStr.push_back('"');
                    break;
                case '\\':
                    outStr.push_back('\\');
                    break;
                case '/':
                    outStr.push_back('/');
                    break;
                case 'b':
                    outStr.push_back('\b');
                    break;
                case 'f':
                    outStr.push_back('\f');
                    break;
                case 'n':
                    outStr.push_back('\n');
                    break;
                case 'r':
                    outStr.push_back('\r');
                    break;
                case 't':
                    outStr.push_back('\t');
                    break;
                case 'u': {
                    std::uint32_t cp{0U};
                    if (!parseHex4(cp)) {
                        return JsonError::MalformedSyntax;
                    }
                    if ((cp >= 0xD800U) && (cp <= 0xDBFFU) && matchLiteral("\\u")) {
                        std::uint32_t low{0U};
                        if (!parseHex4(low) || (low < 0xDC00U) || (low > 0xDFFFU)) {
                            return JsonError::MalformedSyntax;
                        }
                        cp = 0x10000U + (((cp - 0xD800U) << 10U) | (low - 0xDC00U));
                    }
                    appendUtf8(cp, outStr);
                    break;
                }
                default:
                    return JsonError::MalformedSyntax;
            }
        }
        return JsonError::MalformedSyntax;
    }

    [[nodiscard]] JsonError parseNumber(JsonValue& outVal) {
        const std::size_t start{pos_};
        if ((pos_ < src_.size()) && (src_[pos_] == '-')) {
            ++pos_;
        }
        if ((pos_ >= src_.size()) || !isAsciiDigit(src_[pos_])) {
            return JsonError::MalformedSyntax;
        }
        if (src_[pos_] == '0') {
            ++pos_;
        } else {
            while ((pos_ < src_.size()) && isAsciiDigit(src_[pos_])) {
                ++pos_;
            }
        }
        if ((pos_ < src_.size()) && (src_[pos_] == '.')) {
            ++pos_;
            if ((pos_ >= src_.size()) || !isAsciiDigit(src_[pos_])) {
                return JsonError::MalformedSyntax;
            }
            while ((pos_ < src_.size()) && isAsciiDigit(src_[pos_])) {
                ++pos_;
            }
        }
        if ((pos_ < src_.size()) && ((src_[pos_] == 'e') || (src_[pos_] == 'E'))) {
            ++pos_;
            if ((pos_ < src_.size()) && ((src_[pos_] == '+') || (src_[pos_] == '-'))) {
                ++pos_;
            }
            if ((pos_ >= src_.size()) || !isAsciiDigit(src_[pos_])) {
                return JsonError::MalformedSyntax;
            }
            while ((pos_ < src_.size()) && isAsciiDigit(src_[pos_])) {
                ++pos_;
            }
        }

        std::string token{src_.substr(start, pos_ - start)};
        if (const std::lconv* const lc{std::localeconv()};
            (lc != nullptr) && (lc->decimal_point != nullptr) &&
            (lc->decimal_point[0] != '.') && (lc->decimal_point[0] != '\0')) {
            const std::size_t dot{token.find('.')};
            if (dot != std::string::npos) {
                token[dot] = lc->decimal_point[0];
            }
        }
        try {
            std::size_t consumed{0U};
            const double val{std::stod(token, &consumed)};
            if ((consumed != token.size()) || !std::isfinite(val)) {
                return JsonError::MalformedSyntax;
            }
            outVal.kind = JsonKind::Number;
            outVal.numberVal = val;
            return JsonError::Ok;
        } catch (...) {
            return JsonError::MalformedSyntax;
        }
    }

    [[nodiscard]] JsonError parseArray(JsonValue& outVal, std::size_t depth) {
        outVal.kind = JsonKind::Array;
        ++pos_; // skip '['
        skipWs();
        if ((pos_ < src_.size()) && (src_[pos_] == ']')) {
            ++pos_;
            return JsonError::Ok;
        }

        for (;;) {
            skipWs();
            JsonValue elem{};
            const JsonError err{parseValue(elem, depth + 1U)};
            if (err != JsonError::Ok) {
                return err;
            }
            outVal.arrayVal.push_back(std::move(elem));

            skipWs();
            if (pos_ >= src_.size()) {
                return JsonError::MalformedSyntax;
            }
            if (src_[pos_] == ']') {
                ++pos_;
                return JsonError::Ok;
            }
            if (src_[pos_] != ',') {
                return JsonError::MalformedSyntax;
            }
            ++pos_;
        }
    }

    [[nodiscard]] JsonError parseObject(JsonValue& outVal, std::size_t depth) {
        outVal.kind = JsonKind::Object;
        ++pos_; // skip '{'
        skipWs();
        if ((pos_ < src_.size()) && (src_[pos_] == '}')) {
            ++pos_;
            return JsonError::Ok;
        }

        for (;;) {
            skipWs();
            std::string key{};
            const JsonError keyErr{parseString(key)};
            if (keyErr != JsonError::Ok) {
                return keyErr;
            }

            skipWs();
            if ((pos_ >= src_.size()) || (src_[pos_] != ':')) {
                return JsonError::MalformedSyntax;
            }
            ++pos_;

            skipWs();
            JsonValue val{};
            const JsonError valErr{parseValue(val, depth + 1U)};
            if (valErr != JsonError::Ok) {
                return valErr;
            }
            outVal.objectVal[std::move(key)] = std::move(val);

            skipWs();
            if (pos_ >= src_.size()) {
                return JsonError::MalformedSyntax;
            }
            if (src_[pos_] == '}') {
                ++pos_;
                return JsonError::Ok;
            }
            if (src_[pos_] != ',') {
                return JsonError::MalformedSyntax;
            }
            ++pos_;
        }
    }

    [[nodiscard]] JsonError parseValue(JsonValue& outVal, std::size_t depth) {
        // Explicit internal recursion depth bound inside the recursive parser.
        if (depth > maxDepth_) {
            return JsonError::DepthLimitExceeded;
        }
        if (pos_ >= src_.size()) {
            return JsonError::MalformedSyntax;
        }

        const char ch{src_[pos_]};
        if (ch == '{') {
            return parseObject(outVal, depth);
        }
        if (ch == '[') {
            return parseArray(outVal, depth);
        }
        if (ch == '"') {
            outVal.kind = JsonKind::String;
            return parseString(outVal.stringVal);
        }
        if ((ch == 't') && matchLiteral("true")) {
            outVal.kind = JsonKind::Bool;
            outVal.boolVal = true;
            return JsonError::Ok;
        }
        if ((ch == 'f') && matchLiteral("false")) {
            outVal.kind = JsonKind::Bool;
            outVal.boolVal = false;
            return JsonError::Ok;
        }
        if ((ch == 'n') && matchLiteral("null")) {
            outVal.kind = JsonKind::Null;
            return JsonError::Ok;
        }
        if ((ch == '-') || isAsciiDigit(ch)) {
            return parseNumber(outVal);
        }
        return JsonError::MalformedSyntax;
    }

    std::string_view src_{};
    std::size_t pos_{0U};
    std::size_t maxDepth_{JsonLite::kMaxDepth};
};

} // namespace

const JsonValue* JsonValue::find(std::string_view key) const noexcept {
    if (kind != JsonKind::Object) {
        return nullptr;
    }
    const auto it{objectVal.find(key)};
    if (it == objectVal.end()) {
        return nullptr;
    }
    return &it->second;
}

std::string_view JsonValue::getString(std::string_view key) const noexcept {
    const JsonValue* const node{find(key)};
    if ((node == nullptr) || !node->isString()) {
        return std::string_view{};
    }
    return node->stringVal;
}

bool JsonValue::getBool(std::string_view key, bool fallback) const noexcept {
    const JsonValue* const node{find(key)};
    if ((node == nullptr) || !node->isBool()) {
        return fallback;
    }
    return node->boolVal;
}

double JsonValue::getNumber(std::string_view key, double fallback) const noexcept {
    const JsonValue* const node{find(key)};
    if ((node == nullptr) || !node->isNumber()) {
        return fallback;
    }
    return node->numberVal;
}

std::int64_t JsonValue::getInt64(std::string_view key, std::int64_t fallback) const noexcept {
    const JsonValue* const node{find(key)};
    if ((node == nullptr) || !node->isNumber()) {
        return fallback;
    }
    return static_cast<std::int64_t>(node->numberVal);
}

bool JsonValue::readUint64(std::uint64_t& out) const noexcept {
    if ((kind != JsonKind::Number) || !std::isfinite(numberVal) || (numberVal < 0.0) ||
        (std::floor(numberVal) != numberVal)) {
        return false;
    }
    // 2^64 is exact in IEEE-754 double and is the strict exclusive upper bound for uint64_t.
    constexpr double kUpperExclusive{18446744073709551616.0};
    if (numberVal >= kUpperExclusive) {
        return false;
    }
    out = static_cast<std::uint64_t>(numberVal);
    return true;
}

bool JsonValue::readInt64(std::int64_t& out) const noexcept {
    if ((kind != JsonKind::Number) || !std::isfinite(numberVal) ||
        (std::floor(numberVal) != numberVal)) {
        return false;
    }
    // -2^63 and 2^63 are exact in IEEE-754 double.
    constexpr double kMinInclusive{-9223372036854775808.0};
    constexpr double kUpperExclusive{9223372036854775808.0};
    if ((numberVal < kMinInclusive) || (numberVal >= kUpperExclusive)) {
        return false;
    }
    out = static_cast<std::int64_t>(numberVal);
    return true;
}

bool JsonValue::readUint32(std::uint32_t& out) const noexcept {
    std::uint64_t v{0U};
    if (!readUint64(v) || (v > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()))) {
        return false;
    }
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool JsonValue::readStr(std::string_view key, std::string& dst) const {
    const JsonValue* const n{find(key)};
    if (n == nullptr) {
        return true;
    }
    if (!n->isString()) {
        return false;
    }
    dst = n->stringVal;
    return true;
}

bool JsonValue::readBool(std::string_view key, bool& dst) const noexcept {
    const JsonValue* const n{find(key)};
    if (n == nullptr) {
        return true;
    }
    if (!n->isBool()) {
        return false;
    }
    dst = n->boolVal;
    return true;
}

bool JsonValue::readU32(std::string_view key, std::uint32_t& dst) const noexcept {
    const JsonValue* const n{find(key)};
    if (n == nullptr) {
        return true;
    }
    return n->readUint32(dst);
}

bool JsonValue::readU64(std::string_view key, std::uint64_t& dst) const noexcept {
    const JsonValue* const n{find(key)};
    if (n == nullptr) {
        return true;
    }
    return n->readUint64(dst);
}

bool JsonValue::readI64(std::string_view key, std::int64_t& dst) const noexcept {
    const JsonValue* const n{find(key)};
    if (n == nullptr) {
        return true;
    }
    return n->readInt64(dst);
}

bool JsonValue::readStrArr(std::string_view key,
                           std::vector<std::string>& dst,
                           std::size_t maxItems) const {
    const JsonValue* const n{find(key)};
    if (n == nullptr) {
        return true;
    }
    if (!n->isArray() || (n->arrayVal.size() > maxItems)) {
        return false;
    }
    dst.clear();
    dst.reserve(n->arrayVal.size());
    for (const JsonValue& item : n->arrayVal) {
        if (!item.isString()) {
            return false;
        }
        dst.push_back(item.stringVal);
    }
    return true;
}

JsonError JsonLite::parse(std::string_view json, JsonValue& outValue, std::size_t maxDepth) {
    outValue = JsonValue{};
    if (json.empty()) {
        return JsonError::EmptyInput;
    }
    if (json.size() > kMaxPayloadBytes) {
        return JsonError::PayloadTooLarge;
    }
    const std::size_t effectiveDepth{(maxDepth > 0U && maxDepth <= kMaxDepth) ? maxDepth : kMaxDepth};
    JsonParser parser{json, effectiveDepth};
    return parser.parseRoot(outValue);
}

} // namespace tfm::file
