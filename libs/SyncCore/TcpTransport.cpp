/// @file TcpTransport.cpp
/// @brief Cross-platform POSIX and Winsock2 TCP transport implementation.
#include "TcpTransport.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace tfm::sync {

namespace {

#if defined(_WIN32)
class WinsockGuard final {
public:
    WinsockGuard() noexcept {
        WSADATA wsaData{};
        initialized_ = (WSAStartup(MAKEWORD(2, 2), &wsaData) == 0);
    }

    ~WinsockGuard() noexcept {
        if (initialized_) {
            WSACleanup();
        }
    }

    [[nodiscard]] bool ok() const noexcept { return initialized_; }

private:
    bool initialized_{false};
};

[[nodiscard]] bool ensureWinsock() noexcept {
    static const WinsockGuard guard{};
    return guard.ok();
}

constexpr std::intptr_t kInvalidSock{static_cast<std::intptr_t>(INVALID_SOCKET)};

void closeNativeSocket(std::intptr_t handle) noexcept {
    if (handle != kInvalidSock) {
        closesocket(static_cast<SOCKET>(handle));
    }
}
#else
constexpr std::intptr_t kInvalidSock{-1};

void closeNativeSocket(std::intptr_t handle) noexcept {
    if (handle != kInvalidSock) {
        ::close(static_cast<int>(handle));
    }
}
#endif

} // namespace

TcpTransport::TcpTransport() noexcept : socketHandle_{kInvalidSock} {}

TcpTransport::~TcpTransport() noexcept {
    disconnect();
}

bool TcpTransport::connect(std::string_view host,
                           std::uint16_t port,
                           std::uint32_t timeoutMs) {
    disconnect();

    if (host.empty() || (port == 0U)) {
        return false;
    }

#if defined(_WIN32)
    if (!ensureWinsock()) {
        return false;
    }
#endif

    const std::string hostStr{host};
    const std::string portStr{std::to_string(port)};

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* result{nullptr};
    if (getaddrinfo(hostStr.c_str(), portStr.c_str(), &hints, &result) != 0) {
        return false;
    }

    for (addrinfo* rp{result}; rp != nullptr; rp = rp->ai_next) {
#if defined(_WIN32)
        const SOCKET sock{::socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol)};
        if (sock == INVALID_SOCKET) {
            continue;
        }
        const DWORD tv{static_cast<DWORD>(timeoutMs)};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        if (::connect(sock, rp->ai_addr, static_cast<int>(rp->ai_addrlen)) == 0) {
            socketHandle_ = static_cast<std::intptr_t>(sock);
            connected_ = true;
            break;
        }
        closesocket(sock);
#else
        const int sock{::socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol)};
        if (sock < 0) {
            continue;
        }
        timeval tv{};
        tv.tv_sec = static_cast<long>(timeoutMs / 1000U);
        tv.tv_usec = static_cast<long>((timeoutMs % 1000U) * 1000U);
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (::connect(sock, rp->ai_addr, rp->ai_addrlen) == 0) {
            socketHandle_ = static_cast<std::intptr_t>(sock);
            connected_ = true;
            break;
        }
        ::close(sock);
#endif
    }

    freeaddrinfo(result);
    return connected_;
}

void TcpTransport::disconnect() noexcept {
    closeNativeSocket(socketHandle_);
    socketHandle_ = kInvalidSock;
    connected_ = false;
}

bool TcpTransport::isConnected() const noexcept {
    return connected_ && (socketHandle_ != kInvalidSock);
}

std::size_t TcpTransport::read(std::uint8_t* dst,
                               std::size_t maxLen,
                               std::uint32_t timeoutMs) noexcept {
    if (!isConnected() || (dst == nullptr) || (maxLen == 0U)) {
        return 0U;
    }

    const int pollTimeout{
        timeoutMs > static_cast<std::uint32_t>(std::numeric_limits<int>::max())
            ? std::numeric_limits<int>::max()
            : static_cast<int>(timeoutMs)};

#if defined(_WIN32)
    WSAPOLLFD pfd{};
    pfd.fd = static_cast<SOCKET>(socketHandle_);
    pfd.events = POLLRDNORM;
    if (WSAPoll(&pfd, 1U, pollTimeout) <= 0) {
        return 0U;
    }
    const int capped{
        maxLen > static_cast<std::size_t>(std::numeric_limits<int>::max())
            ? std::numeric_limits<int>::max()
            : static_cast<int>(maxLen)};
    const int received{::recv(static_cast<SOCKET>(socketHandle_),
                              reinterpret_cast<char*>(dst),
                              capped,
                              0)};
    if (received <= 0) {
        disconnect();
        return 0U;
    }
    return static_cast<std::size_t>(received);
#else
    pollfd pfd{};
    pfd.fd = static_cast<int>(socketHandle_);
    pfd.events = POLLIN;
    if (::poll(&pfd, 1U, pollTimeout) <= 0) {
        return 0U;
    }
    const ssize_t received{::recv(static_cast<int>(socketHandle_), dst, maxLen, 0)};
    if (received <= 0) {
        disconnect();
        return 0U;
    }
    return static_cast<std::size_t>(received);
#endif
}

std::size_t TcpTransport::write(const std::uint8_t* src,
                                std::size_t len) noexcept {
    if (!isConnected() || (src == nullptr) || (len == 0U)) {
        return 0U;
    }

#if defined(_WIN32)
    const int capped{
        len > static_cast<std::size_t>(std::numeric_limits<int>::max())
            ? std::numeric_limits<int>::max()
            : static_cast<int>(len)};
    const int sent{::send(static_cast<SOCKET>(socketHandle_),
                          reinterpret_cast<const char*>(src),
                          capped,
                          0)};
    if (sent <= 0) {
        disconnect();
        return 0U;
    }
    return static_cast<std::size_t>(sent);
#else
    const ssize_t sent{::send(static_cast<int>(socketHandle_), src, len, 0)};
    if (sent <= 0) {
        disconnect();
        return 0U;
    }
    return static_cast<std::size_t>(sent);
#endif
}

} // namespace tfm::sync
