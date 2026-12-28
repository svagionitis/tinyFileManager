/// @file HttpApiServer.cpp
/// @brief Implementation of cross-platform POSIX / Winsock2 HttpApiServer.
#include "HttpApiServer.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "HttpApiRouter.h"

namespace tfm::media {

namespace {

#if defined(_WIN32)
using NativeSock = SOCKET;
constexpr NativeSock kInvalidSock{INVALID_SOCKET};

void ensureWinsock() noexcept {
    static const bool kInit{[]() noexcept {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }()};
    (void)kInit;
}

void closeNative(NativeSock s) noexcept {
    if (s != INVALID_SOCKET) {
        static_cast<void>(closesocket(s));
    }
}

void setIoTimeout(NativeSock s, std::uint32_t ms) noexcept {
    const auto tv{static_cast<DWORD>(ms)};
    static_cast<void>(setsockopt(s, SOL_SOCKET, SO_RCVTIMEO,
                                 reinterpret_cast<const char*>(&tv),
                                 static_cast<int>(sizeof(tv))));
    static_cast<void>(setsockopt(s, SOL_SOCKET, SO_SNDTIMEO,
                                 reinterpret_cast<const char*>(&tv),
                                 static_cast<int>(sizeof(tv))));
}

std::intptr_t toHandle(NativeSock s) noexcept {
    return static_cast<std::intptr_t>(s);
}

NativeSock fromHandle(std::intptr_t h) noexcept {
    return static_cast<NativeSock>(h);
}
#else
using NativeSock = int;
constexpr NativeSock kInvalidSock{-1};

void ensureWinsock() noexcept {}

void closeNative(NativeSock s) noexcept {
    if (s >= 0) {
        static_cast<void>(close(s));
    }
}

void shutdownNative(NativeSock s) noexcept {
    if (s >= 0) {
        static_cast<void>(shutdown(s, SHUT_RDWR));
    }
}

void setIoTimeout(NativeSock s, std::uint32_t ms) noexcept {
    timeval tv{};
    tv.tv_sec = static_cast<decltype(tv.tv_sec)>(ms / 1000U);
    tv.tv_usec = static_cast<decltype(tv.tv_usec)>((ms % 1000U) * 1000U);
    static_cast<void>(setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)));
    static_cast<void>(setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)));
}

std::intptr_t toHandle(NativeSock s) noexcept {
    return static_cast<std::intptr_t>(s);
}

NativeSock fromHandle(std::intptr_t h) noexcept {
    return static_cast<NativeSock>(h);
}
#endif

constexpr std::size_t kMaxRequestWireBytes{
    HttpApiRouter::kMaxHeaderBytes + HttpApiRouter::kMaxBodyBytes + 4U};

struct AddrInfoDeleter final {
    void operator()(addrinfo* p) const noexcept {
        if (p != nullptr) {
            freeaddrinfo(p);
        }
    }
};

[[nodiscard]] std::string normalizeHost(std::string_view raw) {
    if (raw.empty()) {
        return "127.0.0.1";
    }
    if ((raw.size() >= 2U) && (raw.front() == '[') && (raw.back() == ']')) {
        return std::string{raw.substr(1U, raw.size() - 2U)};
    }
    return std::string{raw};
}

[[nodiscard]] std::uint16_t extractPort(const sockaddr_storage& ss) noexcept {
    if (ss.ss_family == AF_INET) {
        const auto* const sin{reinterpret_cast<const sockaddr_in*>(&ss)};
        return ntohs(sin->sin_port);
    }
    if (ss.ss_family == AF_INET6) {
        const auto* const sin6{reinterpret_cast<const sockaddr_in6*>(&ss)};
        return ntohs(sin6->sin6_port);
    }
    return 0U;
}

} // namespace

HttpApiServer::HttpApiServer(HttpServerConfig cfg, HttpApiRouter& router)
    : cfg_{std::move(cfg)}
    , router_{router} {}

HttpApiServer::~HttpApiServer() {
    stop();
}

bool HttpApiServer::start() {
    if (running_.load()) {
        return true;
    }
    ensureWinsock();

    const std::string host{normalizeHost(cfg_.host)};
    const std::string portStr{std::to_string(cfg_.port)};

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE;

    addrinfo* rawList{nullptr};
    if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &rawList) != 0) {
        return false;
    }
    const std::unique_ptr<addrinfo, AddrInfoDeleter> resolved{rawList};

    NativeSock boundSock{kInvalidSock};
    for (const addrinfo* cur{resolved.get()}; cur != nullptr; cur = cur->ai_next) {
        const NativeSock s{socket(cur->ai_family, cur->ai_socktype, cur->ai_protocol)};
        if (s == kInvalidSock) {
            continue;
        }

        int reuse{1};
#if defined(_WIN32)
        static_cast<void>(setsockopt(s, SOL_SOCKET, SO_REUSEADDR,
                                     reinterpret_cast<const char*>(&reuse),
                                     static_cast<int>(sizeof(reuse))));
#else
        static_cast<void>(setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)));
#endif

        if (cur->ai_family == AF_INET6) {
            int v6Only{cfg_.dualStack ? 0 : 1};
#if defined(_WIN32)
            static_cast<void>(setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY,
                                         reinterpret_cast<const char*>(&v6Only),
                                         static_cast<int>(sizeof(v6Only))));
#else
            static_cast<void>(setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &v6Only, sizeof(v6Only)));
#endif
        }

#if defined(_WIN32)
        const int addrLen{static_cast<int>(cur->ai_addrlen)};
#else
        const socklen_t addrLen{static_cast<socklen_t>(cur->ai_addrlen)};
#endif
        if ((bind(s, cur->ai_addr, addrLen) == 0) && (listen(s, 16) == 0)) {
            boundSock = s;
            break;
        }
        closeNative(s);
    }

    if (boundSock == kInvalidSock) {
        return false;
    }

    sockaddr_storage bound{};
#if defined(_WIN32)
    int boundLen{static_cast<int>(sizeof(bound))};
#else
    socklen_t boundLen{sizeof(bound)};
#endif
    if (getsockname(boundSock, reinterpret_cast<sockaddr*>(&bound), &boundLen) == 0) {
        const std::uint16_t actual{extractPort(bound)};
        boundPort_.store((actual != 0U) ? actual : cfg_.port);
    } else {
        boundPort_.store(cfg_.port);
    }

    listenSock_.store(toHandle(boundSock));
    running_.store(true);
    acceptThread_ = std::thread(&HttpApiServer::acceptLoop, this);
    return true;
}

void HttpApiServer::closeListenSocket() noexcept {
    const std::intptr_t prev{listenSock_.exchange(-1)};
    if (prev != -1) {
        closeNative(fromHandle(prev));
    }
}

void HttpApiServer::stop() noexcept {
    const bool wasRunning{running_.exchange(false)};
#if defined(_WIN32)
    closeListenSocket();
    if (acceptThread_.joinable()) {
        acceptThread_.join();
    }
#else
    const std::intptr_t lh{listenSock_.load()};
    if (lh != -1) {
        shutdownNative(fromHandle(lh));
    }
    if (acceptThread_.joinable()) {
        acceptThread_.join();
    }
    closeListenSocket();
#endif
    if (wasRunning) {
        boundPort_.store(0U);
    }
}

void HttpApiServer::acceptLoop() {
    while (running_.load()) {
        const std::intptr_t lh{listenSock_.load()};
        if (lh == -1) {
            break;
        }
#if !defined(_WIN32)
        pollfd pfd{};
        pfd.fd = fromHandle(lh);
        pfd.events = POLLIN;
        const int ready{poll(&pfd, 1U, 100)};
        if (ready == 0) {
            continue;
        }
        if (ready < 0) {
            if (!running_.load()) {
                break;
            }
            continue;
        }
        if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            if (!running_.load()) {
                break;
            }
        }
        if ((pfd.revents & POLLIN) == 0) {
            continue;
        }
#endif
        const NativeSock client{accept(fromHandle(lh), nullptr, nullptr)};
        if (client == kInvalidSock) {
            if (!running_.load()) {
                break;
            }
            continue;
        }
        handleClient(toHandle(client));
        closeNative(client);
    }
}

void HttpApiServer::handleClient(std::intptr_t clientHandle) const {
    const NativeSock client{fromHandle(clientHandle)};
    setIoTimeout(client, cfg_.ioTimeoutMs);

    std::string raw{};
    raw.reserve(1024U);
    std::array<char, 2048U> buf{};

    while (raw.size() < kMaxRequestWireBytes) {
#if defined(_WIN32)
        const int n{recv(client, buf.data(), static_cast<int>(buf.size()), 0)};
#else
        const auto n{recv(client, buf.data(), buf.size(), 0)};
#endif
        if (n <= 0) {
            break;
        }
        raw.append(buf.data(), static_cast<std::size_t>(n));
        if (raw.find("\r\n\r\n") != std::string::npos) {
            ApiRequest tmp{};
            std::uint16_t tmpStatus{400U};
            if (HttpApiRouter::parseHttpRequest(raw, tmp, tmpStatus)) {
                break;
            }
            if (tmpStatus == 413U) {
                break;
            }
        }
    }

    const ApiResponse resp{router_.handleRaw(raw)};
    const std::string wire{HttpApiRouter::formatHttpResponse(resp)};
    std::size_t sent{0U};
    while (sent < wire.size()) {
#if defined(_WIN32)
        const int n{send(client, wire.data() + sent,
                         static_cast<int>(wire.size() - sent), 0)};
#else
        const auto n{send(client, wire.data() + sent, wire.size() - sent, 0)};
#endif
        if (n <= 0) {
            break;
        }
        sent += static_cast<std::size_t>(n);
    }
}

} // namespace tfm::media
