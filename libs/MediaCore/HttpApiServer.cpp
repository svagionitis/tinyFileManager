/// @file HttpApiServer.cpp
/// @brief Implementation of cross-platform POSIX / Winsock2 HttpApiServer.
#include "HttpApiServer.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <string>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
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

    const NativeSock s{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    if (s == kInvalidSock) {
        return false;
    }

    int reuse{1};
#if defined(_WIN32)
    static_cast<void>(setsockopt(s, SOL_SOCKET, SO_REUSEADDR,
                                 reinterpret_cast<const char*>(&reuse),
                                 static_cast<int>(sizeof(reuse))));
#else
    static_cast<void>(setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(cfg_.port);
    const std::string host{cfg_.host.empty() ? std::string{"127.0.0.1"} : cfg_.host};
    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        closeNative(s);
        return false;
    }

    if (bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        closeNative(s);
        return false;
    }
    if (listen(s, 16) != 0) {
        closeNative(s);
        return false;
    }

    sockaddr_in bound{};
#if defined(_WIN32)
    int boundLen{static_cast<int>(sizeof(bound))};
#else
    socklen_t boundLen{sizeof(bound)};
#endif
    if (getsockname(s, reinterpret_cast<sockaddr*>(&bound), &boundLen) == 0) {
        boundPort_.store(ntohs(bound.sin_port));
    } else {
        boundPort_.store(cfg_.port);
    }

    listenSock_.store(toHandle(s));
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
    closeListenSocket();
    if (acceptThread_.joinable()) {
        acceptThread_.join();
    }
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
