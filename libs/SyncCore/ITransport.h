/// @file ITransport.h
/// @brief Cross-platform non-throwing byte-stream transport seam.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

namespace tfm::sync {

/// @class ITransport
/// @brief Abstract byte-stream interface for TCP, TLS, and offline MockTransport.
class ITransport {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~ITransport() = default;

    /// @brief Open a connection to a remote host and port.
    /// @param[in] host Hostname or IP address.
    /// @param[in] port TCP port number.
    /// @param[in] timeoutMs Connection timeout in milliseconds.
    /// @return True if connected; false on failure.
    [[nodiscard]] virtual bool connect(std::string_view host,
                                       std::uint16_t port,
                                       std::uint32_t timeoutMs) = 0;

    /// @brief Close the active connection if open.
    virtual void disconnect() noexcept = 0;

    /// @brief Query whether the transport is currently connected.
    /// @return True if connected.
    [[nodiscard]] virtual bool isConnected() const noexcept = 0;

    /// @brief Read up to maxLen available bytes without blocking indefinitely.
    /// @param[out] dst Destination buffer.
    /// @param[in] maxLen Maximum bytes to read.
    /// @param[in] timeoutMs Poll timeout in milliseconds.
    /// @return Number of bytes read (0 on timeout, EOF, or disconnect).
    [[nodiscard]] virtual std::size_t read(std::uint8_t* dst,
                                           std::size_t maxLen,
                                           std::uint32_t timeoutMs) noexcept = 0;

    /// @brief Write up to len bytes to the transport.
    /// @param[in] src Source byte buffer.
    /// @param[in] len Number of bytes to send.
    /// @return Number of bytes written (0 on error or disconnect).
    [[nodiscard]] virtual std::size_t write(const std::uint8_t* src,
                                            std::size_t len) noexcept = 0;
};

} // namespace tfm::sync
