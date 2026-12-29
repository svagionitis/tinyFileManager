/// @file TestHttpClient.cpp
/// @brief Edge-case unit and loopback server tests for HttpClientUtils and CurlHttpClient.
#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "HttpClientConfig.h"
#include "HttpClientUtils.h"
#include "NullHttpClient.h"
#include "ZeroHeapGuard.h"

namespace {

using namespace tfm::scraper;

TEST(HttpClientUtilsTest, DetectsCrlfAndNulZeroHeap) {
    tfm::test::ZeroHeapGuard guard{};
    EXPECT_FALSE(hasCrlfOrNul(""));
    EXPECT_FALSE(hasCrlfOrNul("Accept: application/json"));
    EXPECT_TRUE(hasCrlfOrNul("a\rb"));
    EXPECT_TRUE(hasCrlfOrNul("a\nb"));
    EXPECT_TRUE(hasCrlfOrNul(std::string_view{"a\0b", 3U}));
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(HttpClientUtilsTest, ValidatesHeaderPairsAndStripsSensitive) {
    EXPECT_TRUE(isValidHeaderPair("Accept", "application/json"));
    EXPECT_TRUE(isValidHeaderPair("X-Api-Key", "abc123"));
    EXPECT_FALSE(isValidHeaderPair("", "value"));
    EXPECT_FALSE(isValidHeaderPair("Bad:Name", "value"));
    EXPECT_FALSE(isValidHeaderPair("Bad Name", "value"));
    EXPECT_FALSE(isValidHeaderPair("X-Test", "ok\r\nX-Injected: 1"));
    EXPECT_FALSE(isValidHeaderPair("X-Test", "ok\n"));

    std::vector<std::pair<std::string, std::string>> hdrs{
        {"Accept", "application/json"},
        {"Authorization", "Bearer secret"},
        {"x-api-key", "k1"},
        {"Api-Key", "k2"},
        {"Cookie", "sid=1"},
        {"Proxy-Authorization", "Basic x"},
        {"Trakt-Api-Key", "tk"},
        {"User-Agent", "tfm"},
    };
    stripSensitiveHeaders(hdrs);
    ASSERT_EQ(hdrs.size(), 2U);
    EXPECT_EQ(hdrs[0].first, "Accept");
    EXPECT_EQ(hdrs[1].first, "User-Agent");
}

TEST(HttpClientUtilsTest, ClampsTimeouts) {
    EXPECT_EQ(clampTimeoutMs(0U, 8000U), 8000U);
    EXPECT_EQ(clampTimeoutMs(10U), 500U);
    EXPECT_EQ(clampTimeoutMs(500U), 500U);
    EXPECT_EQ(clampTimeoutMs(120000U), 120000U);
    EXPECT_EQ(clampTimeoutMs(999999U), 120000U);
    EXPECT_EQ(clampTimeoutMs(0U, 50U), 500U);
}

TEST(HttpClientUtilsTest, ParsesUrlsAndChecksOrigin) {
    ParsedHttpUrl a{};
    ASSERT_TRUE(parseHttpUrl("HTTPS://Example.COM/api/v1?x=1#frag", a));
    EXPECT_EQ(a.scheme, "https");
    EXPECT_EQ(a.host, "example.com");
    EXPECT_EQ(a.port, 443U);
    EXPECT_EQ(a.pathQuery, "/api/v1?x=1");
    EXPECT_FALSE(a.isIpv6);

    ParsedHttpUrl b{};
    ASSERT_TRUE(parseHttpUrl("https://example.com:443/other", b));
    EXPECT_TRUE(isSameOrigin(a, b));

    ParsedHttpUrl c{};
    ASSERT_TRUE(parseHttpUrl("http://[::1]:8080?q=1", c));
    EXPECT_TRUE(c.isIpv6);
    EXPECT_EQ(c.host, "::1");
    EXPECT_EQ(c.port, 8080U);
    EXPECT_EQ(c.pathQuery, "/?q=1");
    EXPECT_FALSE(isSameOrigin(a, c));

    ParsedHttpUrl bad{};
    EXPECT_FALSE(parseHttpUrl("", bad));
    EXPECT_FALSE(parseHttpUrl("ftp://example.com/file", bad));
    EXPECT_FALSE(parseHttpUrl("https://user:pass@example.com/", bad));
    EXPECT_FALSE(parseHttpUrl("http://example.com:0/", bad));
    EXPECT_FALSE(parseHttpUrl("http://example.com:65536/", bad));
    EXPECT_FALSE(parseHttpUrl("http://example.com:abc/", bad));
    EXPECT_FALSE(parseHttpUrl("http://example.com/bad space", bad));
}

TEST(HttpClientUtilsTest, ResolvesRedirectsAndBlocksDowngrades) {
    ParsedHttpUrl base{};
    ASSERT_TRUE(parseHttpUrl("https://api.example.com/v1/items/1", base));
    std::string out{};

    ASSERT_TRUE(resolveRedirectUrl(base, "https://other.example.com/next", out));
    EXPECT_EQ(out, "https://other.example.com/next");

    ASSERT_TRUE(resolveRedirectUrl(base, "//cdn.example.com/img.png", out));
    EXPECT_EQ(out, "https://cdn.example.com/img.png");

    ASSERT_TRUE(resolveRedirectUrl(base, "/v2/items", out));
    EXPECT_EQ(out, "https://api.example.com/v2/items");

    ASSERT_TRUE(resolveRedirectUrl(base, "2?full=1", out));
    EXPECT_EQ(out, "https://api.example.com/v1/items/2?full=1");

    // Scheme downgrade https -> http blocked.
    EXPECT_FALSE(resolveRedirectUrl(base, "http://api.example.com/v2", out));
    // Non-HTTP schemes and CR/LF rejected.
    EXPECT_FALSE(resolveRedirectUrl(base, "file:///etc/passwd", out));
    EXPECT_FALSE(resolveRedirectUrl(base, "javascript:alert(1)", out));
    EXPECT_FALSE(resolveRedirectUrl(base, "/ok\r\nX: 1", out));
    EXPECT_FALSE(resolveRedirectUrl(base, "   ", out));
}

TEST(HttpClientUtilsTest, BlocksPrivateAndMappedIpv6ZeroHeap) {
    tfm::test::ZeroHeapGuard guard{};
    EXPECT_TRUE(isBlockedIpLiteral("0.0.0.0"));
    EXPECT_TRUE(isBlockedIpLiteral("10.0.0.1"));
    EXPECT_TRUE(isBlockedIpLiteral("100.64.0.1"));
    EXPECT_FALSE(isBlockedIpLiteral("100.63.255.255"));
    EXPECT_TRUE(isBlockedIpLiteral("127.0.0.1"));
    EXPECT_TRUE(isBlockedIpLiteral("169.254.169.254"));
    EXPECT_TRUE(isBlockedIpLiteral("172.16.0.1"));
    EXPECT_TRUE(isBlockedIpLiteral("172.31.255.255"));
    EXPECT_FALSE(isBlockedIpLiteral("172.15.255.255"));
    EXPECT_FALSE(isBlockedIpLiteral("172.32.0.1"));
    EXPECT_TRUE(isBlockedIpLiteral("192.168.1.1"));
    EXPECT_TRUE(isBlockedIpLiteral("224.0.0.1"));
    EXPECT_FALSE(isBlockedIpLiteral("8.8.8.8"));

    EXPECT_TRUE(isBlockedIpLiteral("::"));
    EXPECT_TRUE(isBlockedIpLiteral("::1"));
    EXPECT_TRUE(isBlockedIpLiteral("fc00::1"));
    EXPECT_TRUE(isBlockedIpLiteral("fd12::1"));
    EXPECT_TRUE(isBlockedIpLiteral("fe80::1"));
    EXPECT_TRUE(isBlockedIpLiteral("ff02::1"));
    EXPECT_TRUE(isBlockedIpLiteral("::ffff:127.0.0.1"));
    EXPECT_TRUE(isBlockedIpLiteral("::ffff:169.254.169.254"));
    EXPECT_FALSE(isBlockedIpLiteral("::ffff:8.8.8.8"));
    EXPECT_FALSE(isBlockedIpLiteral("2001:4860:4860::8888"));
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(HttpClientUtilsTest, ParsesRetryAfterHeaderLine) {
    std::uint32_t sec{0U};
    EXPECT_TRUE(parseRetryAfterLine("Retry-After: 12\r\n", sec));
    EXPECT_EQ(sec, 12U);

    EXPECT_TRUE(parseRetryAfterLine("retry-after:\t999\n", sec));
    EXPECT_EQ(sec, 300U);

    EXPECT_FALSE(parseRetryAfterLine("Content-Type: text/plain", sec));
    EXPECT_FALSE(parseRetryAfterLine("Retry-After: -5", sec));
    EXPECT_FALSE(parseRetryAfterLine("Retry-After: Wed, 21 Oct 2015 07:28:00 GMT", sec));
    EXPECT_FALSE(parseRetryAfterLine("Retry-After:   ", sec));
}

TEST(HttpClientUtilsTest, NullClientAlwaysRejects) {
    NullHttpClient nullClient{};
    HttpRequest req{};
    req.url = "https://example.com";
    HttpResponse resp{};
    resp.statusCode = 200U;
    EXPECT_FALSE(nullClient.get(req, resp));
    EXPECT_EQ(resp.statusCode, 0U);
    EXPECT_FALSE(nullClient.post(req, "{}", resp));
    EXPECT_EQ(resp.statusCode, 0U);
}

#ifndef _WIN32

/// @class LoopbackServer
/// @brief Minimal POSIX TCP loopback HTTP server for testing CurlHttpClient offline.
class LoopbackServer final {
public:
    using HandlerFn = std::function<std::string(const std::string& rawReq)>;

    explicit LoopbackServer(HandlerFn handler) : handler_{std::move(handler)} {
        listenFd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listenFd_ < 0) {
            return;
        }
        int opt{1};
        (void)::setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
        addr.sin_port = 0U;
        if (::bind(listenFd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::close(listenFd_);
            listenFd_ = -1;
            return;
        }
        socklen_t len{sizeof(addr)};
        if (::getsockname(listenFd_, reinterpret_cast<struct sockaddr*>(&addr), &len) != 0) {
            ::close(listenFd_);
            listenFd_ = -1;
            return;
        }
        port_ = ::ntohs(addr.sin_port);
        if (::listen(listenFd_, 16) != 0) {
            ::close(listenFd_);
            listenFd_ = -1;
            return;
        }
        thread_ = std::thread([this]() { serveLoop(); });
    }

    ~LoopbackServer() {
        stop_.store(true);
        if (listenFd_ >= 0) {
            ::shutdown(listenFd_, SHUT_RDWR);
            ::close(listenFd_);
            listenFd_ = -1;
        }
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    [[nodiscard]] bool valid() const noexcept { return (listenFd_ >= 0) && (port_ > 0U); }
    [[nodiscard]] std::uint16_t port() const noexcept { return port_; }
    [[nodiscard]] std::string url(const std::string& path) const {
        return "http://127.0.0.1:" + std::to_string(port_) + path;
    }

private:
    void serveLoop() {
        while (!stop_.load()) {
            struct sockaddr_in client{};
            socklen_t len{sizeof(client)};
            const int fd{
                ::accept(listenFd_, reinterpret_cast<struct sockaddr*>(&client), &len)};
            if (fd < 0) {
                break;
            }
            std::string raw{};
            char buf[2048]{};
            for (;;) {
                const ssize_t n{::recv(fd, buf, sizeof(buf), 0)};
                if (n <= 0) {
                    break;
                }
                raw.append(buf, static_cast<std::size_t>(n));
                const std::size_t hdrEnd{raw.find("\r\n\r\n")};
                if (hdrEnd != std::string::npos) {
                    std::size_t contentLen{0U};
                    const std::size_t clPos{raw.find("Content-Length: ")};
                    if ((clPos != std::string::npos) && (clPos < hdrEnd)) {
                        contentLen = static_cast<std::size_t>(
                            std::strtoul(raw.c_str() + clPos + 16U, nullptr, 10));
                    }
                    if (raw.size() >= (hdrEnd + 4U + contentLen)) {
                        break;
                    }
                }
            }
            const std::string resp{handler_(raw)};
            std::size_t sent{0U};
            while (sent < resp.size()) {
                const ssize_t n{::send(fd, resp.data() + sent, resp.size() - sent, 0)};
                if (n <= 0) {
                    break;
                }
                sent += static_cast<std::size_t>(n);
            }
            ::close(fd);
        }
    }

    HandlerFn handler_{};
    int listenFd_{-1};
    std::uint16_t port_{0U};
    std::atomic<bool> stop_{false};
    std::thread thread_{};
};

TEST(HttpClientLoopbackTest, LiveBackendHandlesGetPostRetryCapsAndRedirects) {
    if (!hasHttpBackend()) {
        GTEST_SKIP() << "No live HTTP backend compiled in.";
    }

    LoopbackServer server([](const std::string& rawReq) -> std::string {
        if (rawReq.rfind("GET /ok", 0U) == 0U) {
            return "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello";
        }
        if (rawReq.rfind("POST /echo", 0U) == 0U) {
            const std::size_t sep{rawReq.find("\r\n\r\n")};
            const std::string body{(sep == std::string::npos) ? std::string{}
                                                              : rawReq.substr(sep + 4U)};
            return "HTTP/1.1 201 Created\r\nContent-Length: " + std::to_string(body.size()) +
                   "\r\nConnection: close\r\n\r\n" + body;
        }
        if (rawReq.rfind("GET /429", 0U) == 0U) {
            return "HTTP/1.1 429 Too Many Requests\r\nRetry-After: 7\r\n"
                   "Content-Length: 4\r\nConnection: close\r\n\r\nwait";
        }
        if (rawReq.rfind("GET /big", 0U) == 0U) {
            const std::string big(2048U, 'X');
            return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(big.size()) +
                   "\r\nConnection: close\r\n\r\n" + big;
        }
        if (rawReq.rfind("GET /redir", 0U) == 0U) {
            return "HTTP/1.1 302 Found\r\nLocation: /ok\r\nContent-Length: 0\r\n"
                   "Connection: close\r\n\r\n";
        }
        if (rawReq.rfind("GET /loop", 0U) == 0U) {
            return "HTTP/1.1 302 Found\r\nLocation: /loop\r\nContent-Length: 0\r\n"
                   "Connection: close\r\n\r\n";
        }
        if (rawReq.rfind("POST /seeother", 0U) == 0U) {
            return "HTTP/1.1 303 See Other\r\nLocation: /ok\r\nContent-Length: 0\r\n"
                   "Connection: close\r\n\r\n";
        }
        return "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    });
    ASSERT_TRUE(server.valid());

    // 1. Default config (allowPrivateTargets = false) blocks loopback and redacts secret query.
    std::string lastLogHost{};
    std::string lastLogErr{};
    HttpClientConfig pubCfg{};
    pubCfg.onLog = [&](const HttpLogEvent& ev) {
        lastLogHost.assign(ev.host);
        lastLogErr.assign(ev.error);
    };
    auto pubClient{makeHttpClient(pubCfg)};
    ASSERT_NE(pubClient, nullptr);
    HttpRequest blockedReq{};
    blockedReq.url = server.url("/ok?api_key=SUPER_SECRET");
    HttpResponse resp{};
    EXPECT_FALSE(pubClient->get(blockedReq, resp));
    EXPECT_EQ(resp.statusCode, 0U);
    EXPECT_EQ(lastLogErr, "blocked_url");
    EXPECT_EQ(lastLogHost.find("SUPER_SECRET"), std::string::npos);

    // 2. LAN client (allowPrivateTargets = true).
    std::mutex logMtx{};
    HttpClientConfig lanCfg{};
    lanCfg.allowPrivateTargets = true;
    lanCfg.maxRedirects = 3U;
    lanCfg.onLog = [&](const HttpLogEvent& ev) {
        std::lock_guard<std::mutex> lock{logMtx};
        lastLogHost.assign(ev.host);
        lastLogErr.assign(ev.error);
    };
    auto lanClient{makeHttpClient(lanCfg)};
    ASSERT_NE(lanClient, nullptr);

    // GET + redacted log.
    HttpRequest okReq{};
    okReq.url = server.url("/ok?api_key=SECRET");
    ASSERT_TRUE(lanClient->get(okReq, resp));
    EXPECT_EQ(resp.statusCode, 200U);
    EXPECT_EQ(resp.body, "hello");
    EXPECT_EQ(lastLogHost, "127.0.0.1");

    // POST body echo.
    HttpRequest postReq{};
    postReq.url = server.url("/echo");
    ASSERT_TRUE(lanClient->post(postReq, "{\"k\":\"v\"}", resp));
    EXPECT_EQ(resp.statusCode, 201U);
    EXPECT_EQ(resp.body, "{\"k\":\"v\"}");

    // Header injection blocked.
    HttpRequest badHdrReq{};
    badHdrReq.url = server.url("/ok");
    badHdrReq.headers.emplace_back("X-Bad", "v\r\nInjected: 1");
    EXPECT_FALSE(lanClient->get(badHdrReq, resp));
    EXPECT_EQ(lastLogErr, "invalid_header");

    // 429 Retry-After parsed.
    HttpRequest raReq{};
    raReq.url = server.url("/429");
    ASSERT_TRUE(lanClient->get(raReq, resp));
    EXPECT_EQ(resp.statusCode, 429U);
    EXPECT_EQ(resp.retryAfterSec, 7U);

    // maxBodyBytes streaming abort.
    HttpRequest bigReq{};
    bigReq.url = server.url("/big");
    bigReq.maxBodyBytes = 256U;
    EXPECT_FALSE(lanClient->get(bigReq, resp));
    EXPECT_EQ(resp.statusCode, 0U);
    EXPECT_EQ(lastLogErr, "body_too_large");

    // Relative redirect works.
    HttpRequest redirReq{};
    redirReq.url = server.url("/redir");
    ASSERT_TRUE(lanClient->get(redirReq, resp));
    EXPECT_EQ(resp.statusCode, 200U);
    EXPECT_EQ(resp.body, "hello");

    // Redirect loop stops at maxRedirects.
    HttpRequest loopReq{};
    loopReq.url = server.url("/loop");
    EXPECT_FALSE(lanClient->get(loopReq, resp));
    EXPECT_EQ(lastLogErr, "too_many_redirects");

    // 303 converts POST -> GET.
    HttpRequest seeOtherReq{};
    seeOtherReq.url = server.url("/seeother");
    ASSERT_TRUE(lanClient->post(seeOtherReq, "ignored", resp));
    EXPECT_EQ(resp.statusCode, 200U);
    EXPECT_EQ(resp.body, "hello");

    // Concurrent GET requests.
    std::atomic<std::uint32_t> okCount{0U};
    std::vector<std::thread> workers{};
    for (int i{0}; i < 8; ++i) {
        workers.emplace_back([&]() {
            HttpRequest r{};
            r.url = server.url("/ok");
            HttpResponse out{};
            if (lanClient->get(r, out) && (out.statusCode == 200U) && (out.body == "hello")) {
                okCount.fetch_add(1U);
            }
        });
    }
    for (auto& t : workers) {
        t.join();
    }
    EXPECT_EQ(okCount.load(), 8U);
}

#endif // !_WIN32

} // namespace
