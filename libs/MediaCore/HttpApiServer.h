/// @file HttpApiServer.h
/// @brief Cross-platform loopback-default TCP listener driving HttpApiRouter (zero Qt).
#pragma once

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <string>
#include <thread>

#include "HttpApiRouter.h"

namespace tfm::media {

/// @struct HttpServerConfig
/// @brief Bind, timeout, and queue configuration for HttpApiServer.
struct HttpServerConfig final {
    std::string host{"127.0.0.1"};    ///< Default loopback bind (supports IPv4, IPv6, hostnames).
    std::uint16_t port{7878U};        ///< Listening port (0 selects an ephemeral OS port).
    std::uint32_t ioTimeoutMs{5000U}; ///< Per-connection read/write timeout in milliseconds.
    std::size_t maxQueuedJobs{64U};   ///< Advisory bound for queue sink implementations.
    bool dualStack{true};             ///< Clear IPV6_V6ONLY on AF_INET6 sockets when supported.
};

/// @class HttpApiServer
/// @brief RAII POSIX / Winsock2 single-request-per-connection HTTP/1.1 listener.
class HttpApiServer final {
public:
    /// @brief Construct a stopped server bound to router.
    HttpApiServer(HttpServerConfig cfg, HttpApiRouter& router);

    /// @brief Stop the listener and join the accept thread cleanly.
    ~HttpApiServer();

    HttpApiServer(const HttpApiServer&) = delete;
    HttpApiServer& operator=(const HttpApiServer&) = delete;
    HttpApiServer(HttpApiServer&&) = delete;
    HttpApiServer& operator=(HttpApiServer&&) = delete;

    /// @brief Bind, listen, and launch the background accept loop (idempotent when running).
    [[nodiscard]] bool start();

    /// @brief Signal shutdown, close the listen socket, and join the worker thread.
    void stop() noexcept;

    /// @brief Check whether the listener loop is currently active.
    [[nodiscard]] bool isRunning() const noexcept { return running_.load(); }

    /// @brief Return the actual bound TCP port (useful when cfg.port == 0).
    [[nodiscard]] std::uint16_t boundPort() const noexcept { return boundPort_.load(); }

private:
    void acceptLoop();
    void handleClient(std::intptr_t clientHandle) const;
    void closeListenSocket() noexcept;

    HttpServerConfig cfg_{};
    HttpApiRouter& router_;
    std::atomic<bool> running_{false};
    std::atomic<std::uint16_t> boundPort_{0U};
    std::atomic<std::intptr_t> listenSock_{-1};
    std::thread acceptThread_{};
};

} // namespace tfm::media
