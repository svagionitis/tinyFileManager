/// @file MockTransport.h
/// @brief In-memory byte-stream transport seam for fragmented protocol tests.
#pragma once

#include <cstddef>
#include <cstdint>

#include <deque>
#include <vector>

namespace tfm::test {

/// @class MockTransport
/// @brief Deterministic byte-stream mock supporting fragmented reads and disconnects.
class MockTransport final {
public:
    /// @brief Enqueue bytes to be returned by subsequent read() calls.
    /// @param[in] bytes Raw payload bytes to stage in the receive queue.
    void feedRx(const std::vector<std::uint8_t>& bytes);

    /// @brief Configure the maximum bytes returned per read() call (0 = unlimited).
    /// @param[in] maxChunkBytes Fragmentation limit per read().
    void setMaxReadChunk(std::size_t maxChunkBytes) noexcept;

    /// @brief Simulate a transport disconnect state.
    /// @param[in] connected True for open transport; false for disconnected.
    void setConnected(bool connected) noexcept;

    /// @brief Check whether transport is currently connected.
    /// @return True if connected.
    [[nodiscard]] bool isConnected() const noexcept;

    /// @brief Read up to maxLen bytes from the receive queue.
    /// @param[out] dst Destination buffer.
    /// @param[in] maxLen Maximum bytes to copy into dst.
    /// @return Number of bytes copied (0 if disconnected or empty).
    [[nodiscard]] std::size_t read(std::uint8_t* dst, std::size_t maxLen) noexcept;

    /// @brief Record outbound bytes written by the component under test.
    /// @param[in] src Source byte buffer.
    /// @param[in] len Number of bytes to write.
    /// @return Number of bytes accepted (0 if disconnected).
    [[nodiscard]] std::size_t write(const std::uint8_t* src, std::size_t len);

    /// @brief Inspect all outbound bytes captured so far.
    /// @return Reference to accumulated TX byte buffer.
    [[nodiscard]] const std::vector<std::uint8_t>& txBytes() const noexcept;

    /// @brief Clear captured TX bytes.
    void clearTx() noexcept;

private:
    std::deque<std::uint8_t> rxQueue_{};
    std::vector<std::uint8_t> txLog_{};
    std::size_t maxReadChunk_{0U};
    bool connected_{true};
};

} // namespace tfm::test
