/// @file TcpTransport.h
/// @brief Cross-platform POSIX / Winsock2 TCP byte-stream transport.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

#include "ITransport.h"

namespace tfm::sync {

/// @class TcpTransport
/// @brief RAII TCP socket transport supporting Linux (POSIX) and Windows (Winsock2).
class TcpTransport final : public ITransport {
public:
    /// @brief Construct an unconnected TcpTransport.
    TcpTransport() noexcept;

    /// @brief Destructor closing any open socket handle.
    ~TcpTransport() noexcept override;

    TcpTransport(const TcpTransport&) = delete;
    TcpTransport& operator=(const TcpTransport&) = delete;

    /// @copydoc ITransport::connect
    [[nodiscard]] bool connect(std::string_view host,
                               std::uint16_t port,
                               std::uint32_t timeoutMs) override;

    /// @copydoc ITransport::disconnect
    void disconnect() noexcept override;

    /// @copydoc ITransport::isConnected
    [[nodiscard]] bool isConnected() const noexcept override;

    /// @copydoc ITransport::read
    [[nodiscard]] std::size_t read(std::uint8_t* dst,
                                   std::size_t maxLen,
                                   std::uint32_t timeoutMs) noexcept override;

    /// @copydoc ITransport::write
    [[nodiscard]] std::size_t write(const std::uint8_t* src,
                                    std::size_t len) noexcept override;

private:
    std::intptr_t socketHandle_{-1};
    bool connected_{false};
};

} // namespace tfm::sync
