/// @file SyncValueObjects.cpp
/// @brief Implementation of SyncCore value object validation.
#include "SyncValueObjects.h"

#include <cstddef>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "AsciiUtils.h"

namespace tfm::sync {

namespace {

[[nodiscard]] bool isValidSlug(std::string_view raw, std::size_t maxLen) noexcept {
    if (raw.empty() || raw.size() > maxLen) {
        return false;
    }

    for (const char ch : raw) {
        const bool isAllowed{
            tfm::file::isAsciiAlpha(ch) ||
            tfm::file::isAsciiDigit(ch) ||
            (ch == '-') ||
            (ch == '_')};
        if (!isAllowed) {
            return false;
        }
    }
    return true;
}

} // namespace

NodeId::NodeId(std::string val) noexcept : value_{std::move(val)} {}

std::optional<NodeId> NodeId::create(std::string_view raw) {
    if (!isValidSlug(raw, kMaxLength)) {
        return std::nullopt;
    }
    return NodeId{std::string{raw}};
}

LibraryId::LibraryId(std::string val) noexcept : value_{std::move(val)} {}

std::optional<LibraryId> LibraryId::create(std::string_view raw) {
    if (!isValidSlug(raw, kMaxLength)) {
        return std::nullopt;
    }
    return LibraryId{std::string{raw}};
}

MqttTopic::MqttTopic(std::string val) noexcept : value_{std::move(val)} {}

std::optional<MqttTopic> MqttTopic::create(std::string_view raw) {
    if (raw.empty() || raw.size() > kMaxLength) {
        return std::nullopt;
    }

    for (const char ch : raw) {
        if (ch == '\0') {
            return std::nullopt;
        }
    }
    return MqttTopic{std::string{raw}};
}

bool MqttTopic::isPublishValid() const noexcept {
    for (const char ch : value_) {
        if ((ch == '+') || (ch == '#')) {
            return false;
        }
    }
    return true;
}

} // namespace tfm::sync
