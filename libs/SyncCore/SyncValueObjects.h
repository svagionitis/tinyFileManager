/// @file SyncValueObjects.h
/// @brief Strongly-typed SyncCore value objects enforcing wire and topic invariants.
#pragma once

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>

namespace tfm::sync {

/// @class NodeId
/// @brief Validated ASCII identifier for a sync node ([a-zA-Z0-9_-], length [1, 48]).
class NodeId final {
public:
    static constexpr std::size_t kMaxLength{48U};

    /// @brief Validate and create a NodeId from an untrusted string.
    /// @param[in] raw Candidate node identifier.
    /// @return Validated NodeId, or std::nullopt if invariants fail.
    [[nodiscard]] static std::optional<NodeId> create(std::string_view raw);

    /// @brief Return identifier view.
    /// @return Non-empty validated ASCII string view.
    [[nodiscard]] std::string_view view() const noexcept { return value_; }

    /// @brief Return identifier string.
    /// @return Const reference to underlying string.
    [[nodiscard]] const std::string& str() const noexcept { return value_; }

    /// @brief Equality comparison.
    [[nodiscard]] bool operator==(const NodeId& other) const noexcept { return value_ == other.value_; }

    /// @brief Inequality comparison.
    [[nodiscard]] bool operator!=(const NodeId& other) const noexcept { return value_ != other.value_; }

    /// @brief Ordering comparison.
    [[nodiscard]] bool operator<(const NodeId& other) const noexcept { return value_ < other.value_; }

private:
    explicit NodeId(std::string val) noexcept;

    std::string value_{};
};

/// @class LibraryId
/// @brief Validated ASCII identifier for a synchronized library ([a-zA-Z0-9_-], length [1, 48]).
class LibraryId final {
public:
    static constexpr std::size_t kMaxLength{48U};

    /// @brief Validate and create a LibraryId from an untrusted string.
    /// @param[in] raw Candidate library identifier.
    /// @return Validated LibraryId, or std::nullopt if invariants fail.
    [[nodiscard]] static std::optional<LibraryId> create(std::string_view raw);

    /// @brief Return identifier view.
    /// @return Non-empty validated ASCII string view.
    [[nodiscard]] std::string_view view() const noexcept { return value_; }

    /// @brief Return identifier string.
    /// @return Const reference to underlying string.
    [[nodiscard]] const std::string& str() const noexcept { return value_; }

    /// @brief Equality comparison.
    [[nodiscard]] bool operator==(const LibraryId& other) const noexcept { return value_ == other.value_; }

    /// @brief Inequality comparison.
    [[nodiscard]] bool operator!=(const LibraryId& other) const noexcept { return value_ != other.value_; }

private:
    explicit LibraryId(std::string val) noexcept;

    std::string value_{};
};

/// @class MqttTopic
/// @brief Validated MQTT v3.1.1 topic string (length [1, 1024], no NUL bytes).
class MqttTopic final {
public:
    static constexpr std::size_t kMaxLength{1024U};

    /// @brief Validate and create an MqttTopic (allows wildcards for SUBSCRIBE filters).
    /// @param[in] raw Candidate topic or filter string.
    /// @return Validated MqttTopic, or std::nullopt if empty, oversized, or containing NUL.
    [[nodiscard]] static std::optional<MqttTopic> create(std::string_view raw);

    /// @brief Check whether this topic is valid for PUBLISH (no '+' or '#' wildcards).
    /// @return True if no MQTT wildcard characters are present.
    [[nodiscard]] bool isPublishValid() const noexcept;

    /// @brief Return topic view.
    /// @return Non-empty validated topic string view.
    [[nodiscard]] std::string_view view() const noexcept { return value_; }

    /// @brief Return topic string.
    /// @return Const reference to underlying string.
    [[nodiscard]] const std::string& str() const noexcept { return value_; }

    /// @brief Equality comparison.
    [[nodiscard]] bool operator==(const MqttTopic& other) const noexcept { return value_ == other.value_; }

private:
    explicit MqttTopic(std::string val) noexcept;

    std::string value_{};
};

/// @class SyncRevision
/// @brief Explicit monotonic Lamport revision counter for sync entries.
class SyncRevision final {
public:
    /// @brief Construct a revision counter.
    /// @param[in] value Initial revision number.
    explicit constexpr SyncRevision(std::uint64_t value = 0U) noexcept : value_{value} {}

    /// @brief Return raw revision number.
    /// @return Unsigned 64-bit revision counter.
    [[nodiscard]] constexpr std::uint64_t value() const noexcept { return value_; }

    /// @brief Return next revision (saturates at UINT64_MAX to prevent wraparound).
    /// @return Incremented SyncRevision.
    [[nodiscard]] constexpr SyncRevision next() const noexcept {
        if (value_ == ~std::uint64_t{0U}) {
            return SyncRevision{value_};
        }
        return SyncRevision{value_ + 1U};
    }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(SyncRevision other) const noexcept { return value_ == other.value_; }

    /// @brief Inequality comparison.
    [[nodiscard]] constexpr bool operator!=(SyncRevision other) const noexcept { return value_ != other.value_; }

    /// @brief Ordering comparison.
    [[nodiscard]] constexpr bool operator<(SyncRevision other) const noexcept { return value_ < other.value_; }

    /// @brief Greater-than comparison.
    [[nodiscard]] constexpr bool operator>(SyncRevision other) const noexcept { return value_ > other.value_; }

private:
    std::uint64_t value_{0U};
};

} // namespace tfm::sync
