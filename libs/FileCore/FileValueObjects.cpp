/// @file FileValueObjects.cpp
/// @brief Implementation of ContentHash and RelativePath value objects.
#include "FileValueObjects.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::file {

std::optional<ContentHash> ContentHash::fromHex(std::string_view hex) noexcept {
    if (hex.size() != kHexLength) {
        return std::nullopt;
    }

    DigestArray bytes{};
    for (std::size_t idx{0U}; idx < kDigestSize; ++idx) {
        std::uint8_t hi{0U};
        std::uint8_t lo{0U};
        if (!parseHexNibble(hex[idx * 2U], hi) || !parseHexNibble(hex[(idx * 2U) + 1U], lo)) {
            return std::nullopt;
        }
        bytes[idx] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(hi) << 4U) | lo);
    }
    return ContentHash{bytes};
}

void ContentHash::toHex(std::array<char, kHexLength>& outHex) const noexcept {
    static constexpr char kDigits[16]{
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'
    };

    for (std::size_t idx{0U}; idx < kDigestSize; ++idx) {
        const std::uint8_t byte{digest_[idx]};
        outHex[idx * 2U] = kDigits[(byte >> 4U) & 0x0FU];
        outHex[(idx * 2U) + 1U] = kDigits[byte & 0x0FU];
    }
}

std::string ContentHash::toHexString() const {
    std::array<char, kHexLength> buf{};
    toHex(buf);
    return std::string{buf.data(), buf.size()};
}

bool ContentHash::isZero() const noexcept {
    for (std::uint8_t byte : digest_) {
        if (byte != 0U) {
            return false;
        }
    }
    return true;
}

RelativePath::RelativePath(std::string normalized) noexcept : path_{std::move(normalized)} {}

std::optional<RelativePath> RelativePath::create(std::string_view raw) {
    if (raw.empty()) {
        return std::nullopt;
    }

    // Reject NUL bytes, leading absolute roots, and Windows drive-letter prefixes.
    if (raw.find('\0') != std::string_view::npos) {
        return std::nullopt;
    }
    if (raw[0] == '/' || raw[0] == '\\') {
        return std::nullopt;
    }
    if (raw.size() >= 2U && isAsciiAlpha(raw[0]) && raw[1] == ':') {
        return std::nullopt;
    }

    std::string temp{};
    temp.reserve(raw.size());
    for (char ch : raw) {
        temp.push_back((ch == '\\') ? '/' : ch);
    }

    std::vector<std::string_view> parts{};
    std::size_t pos{0U};
    while (pos < temp.size()) {
        const std::size_t slash{temp.find('/', pos)};
        const std::size_t end{(slash == std::string::npos) ? temp.size() : slash};
        const std::string_view seg{temp.data() + pos, end - pos};

        if (seg == "..") {
            return std::nullopt;
        }
        if (!seg.empty() && seg != ".") {
            parts.push_back(seg);
        }

        if (slash == std::string::npos) {
            break;
        }
        pos = slash + 1U;
    }

    if (parts.empty()) {
        return std::nullopt;
    }

    std::string norm{};
    norm.reserve(temp.size());
    for (std::size_t idx{0U}; idx < parts.size(); ++idx) {
        if (idx > 0U) {
            norm.push_back('/');
        }
        norm.append(parts[idx]);
    }
    return RelativePath{std::move(norm)};
}

std::string_view RelativePath::fileName() const noexcept {
    const std::size_t slash{path_.rfind('/')};
    if (slash == std::string::npos) {
        return path_;
    }
    return std::string_view{path_.data() + slash + 1U, path_.size() - slash - 1U};
}

std::string_view RelativePath::parentView() const noexcept {
    const std::size_t slash{path_.rfind('/')};
    if (slash == std::string::npos) {
        return std::string_view{};
    }
    return std::string_view{path_.data(), slash};
}

} // namespace tfm::file
