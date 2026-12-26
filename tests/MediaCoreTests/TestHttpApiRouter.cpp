/// @file TestHttpApiRouter.cpp
/// @brief Unit, MC/DC auth, and fault-injection tests for HttpApiRouter.

#include <cstdint>
#include <cstring>

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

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
#include <unistd.h>
#endif

#include <gtest/gtest.h>

#include "BoundedApiJobQueue.h"
#include "HttpApiRouter.h"
#include "HttpApiServer.h"

namespace {

class StubJobSink final : public tfm::media::IApiJobSink {
public:
    bool accept{true};
    std::vector<tfm::media::ApiJobKind> seen{};

    tfm::media::ApiQueueResult enqueue(tfm::media::ApiJobKind kind,
                                       std::string_view) override {
        if (!accept) {
            return {false, {}, "busy"};
        }
        seen.push_back(kind);
        return {true, "job-" + std::to_string(seen.size()), "ok"};
    }

    std::string statusJson() const override {
        return "{\"queued\":" + std::to_string(seen.size()) + "}";
    }
};

TEST(HttpApiRouterTests, HealthIsPublicAndAuthFailsClosed) {
    StubJobSink sink{};
    tfm::media::HttpApiRouter noKeyRouter{tfm::media::ApiAuthConfig{}, sink};

    const auto health{noKeyRouter.handleRaw("GET /api/v1/health HTTP/1.1\r\nHost: localhost\r\n\r\n")};
    EXPECT_EQ(health.statusCode, 200U);
    EXPECT_EQ(health.body, "{\"ok\":true}");

    // Empty configured key fails closed (401) even if caller sends an api-key header.
    const auto denied{noKeyRouter.handleRaw(
        "GET /api/v1/status HTTP/1.1\r\napi-key: anything\r\n\r\n")};
    EXPECT_EQ(denied.statusCode, 401U);

    tfm::media::HttpApiRouter authRouter{tfm::media::ApiAuthConfig{"secret-123"}, sink};
    EXPECT_EQ(authRouter.handleRaw("GET /api/v1/status HTTP/1.1\r\n\r\n").statusCode, 401U);
    EXPECT_EQ(authRouter.handleRaw("GET /api/v1/status HTTP/1.1\r\napi-key: wrong\r\n\r\n").statusCode, 401U);
    EXPECT_EQ(authRouter.handleRaw("GET /api/v1/status HTTP/1.1\r\nX-Api-Key: secret-123\r\n\r\n").statusCode, 200U);
}

TEST(HttpApiRouterTests, AllQueueTriggersMethodsAndErrors) {
    StubJobSink sink{};
    tfm::media::HttpApiRouter router{tfm::media::ApiAuthConfig{"k"}, sink};

    const std::pair<const char*, tfm::media::ApiJobKind> kRoutes[]{
        {"/api/v1/queue/scan", tfm::media::ApiJobKind::Scan},
        {"/api/v1/queue/scrape", tfm::media::ApiJobKind::Scrape},
        {"/api/v1/queue/rename", tfm::media::ApiJobKind::Rename},
        {"/api/v1/queue/subs", tfm::media::ApiJobKind::Subs},
        {"/api/v1/queue/export", tfm::media::ApiJobKind::Export},
        {"/api/v1/queue/postproc", tfm::media::ApiJobKind::PostProcess}};

    for (std::size_t i{0U}; i < 6U; ++i) {
        const std::string raw{"POST " + std::string{kRoutes[i].first} +
                              " HTTP/1.1\r\napi-key: k\r\nContent-Length: 2\r\n\r\n{}"};
        const auto resp{router.handleRaw(raw)};
        EXPECT_EQ(resp.statusCode, 202U);
        EXPECT_NE(resp.body.find("\"queued\":true"), std::string::npos);
        ASSERT_EQ(sink.seen.size(), i + 1U);
        EXPECT_EQ(sink.seen[i], kRoutes[i].second);
    }

    // Wrong verb -> 405; unknown path -> 404; full queue -> 429.
    EXPECT_EQ(router.handleRaw("GET /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\n\r\n").statusCode, 405U);
    EXPECT_EQ(router.handleRaw("POST /api/v1/health HTTP/1.1\r\n\r\n").statusCode, 405U);
    EXPECT_EQ(router.handleRaw("GET /api/v1/unknown HTTP/1.1\r\napi-key: k\r\n\r\n").statusCode, 404U);

    sink.accept = false;
    EXPECT_EQ(router.handleRaw("POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\n\r\n").statusCode, 429U);
}

TEST(HttpApiRouterTests, RejectsTraversalChunkedOversizedAndFormatsResponse) {
    StubJobSink sink{};
    tfm::media::HttpApiRouter router{tfm::media::ApiAuthConfig{"k"}, sink};

    EXPECT_EQ(router.handleRaw("GET /api/v1/../secret HTTP/1.1\r\napi-key: k\r\n\r\n").statusCode, 400U);
    EXPECT_EQ(router.handleRaw("POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\nTransfer-Encoding: chunked\r\n\r\n").statusCode, 400U);
    EXPECT_EQ(router.handleRaw("BADREQUEST").statusCode, 400U);

    const std::string bigBody(tfm::media::HttpApiRouter::kMaxBodyBytes + 1U, 'a');
    EXPECT_EQ(router.handleRaw("POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\n\r\n" + bigBody).statusCode, 413U);

    const std::string wire{tfm::media::HttpApiRouter::formatHttpResponse({200U, "application/json", "{\"ok\":true}"})};
    EXPECT_NE(wire.find("HTTP/1.1 200 OK\r\n"), std::string::npos);
    EXPECT_NE(wire.find("Content-Length: 11\r\n"), std::string::npos);
}

TEST(HttpApiRouterTests, DistinguishesMalformed400FromOversized413ContentLength) {
    StubJobSink sink{};
    tfm::media::HttpApiRouter router{tfm::media::ApiAuthConfig{"k"}, sink};

    // Malformed Content-Length headers -> 400 Bad Request.
    const char* const kBadValues[]{"", "abc", "-1", "99999abc", "12 34"};
    for (const char* bad : kBadValues) {
        const std::string raw{"POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\nContent-Length: " +
                              std::string{bad} + "\r\n\r\n"};
        EXPECT_EQ(router.handleRaw(raw).statusCode, 400U) << "val=" << bad;
    }

    // Valid unsigned integer exceeding kMaxBodyBytes -> 413 Payload Too Large.
    EXPECT_EQ(router.handleRaw("POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\n"
                               "Content-Length: 65537\r\n\r\n").statusCode, 413U);
    EXPECT_EQ(router.handleRaw("POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\n"
                               "Content-Length: 999999999999\r\n\r\n").statusCode, 413U);

    // Exact boundary values 0 and 65536 are accepted.
    EXPECT_EQ(router.handleRaw("POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\n"
                               "Content-Length: 0\r\n\r\n").statusCode, 202U);
    const std::string maxBody(tfm::media::HttpApiRouter::kMaxBodyBytes, 'x');
    EXPECT_EQ(router.handleRaw("POST /api/v1/queue/scan HTTP/1.1\r\napi-key: k\r\n"
                               "Content-Length: 65536\r\n\r\n" + maxBody).statusCode, 202U);
}

TEST(HttpApiRouterTests, LoopbackServerServesHealthAuthQueueAndStopsCleanly) {
    StubJobSink sink{};
    tfm::media::HttpApiRouter router{tfm::media::ApiAuthConfig{"tok-xyz"}, sink};
    tfm::media::HttpServerConfig cfg{};
    cfg.host = "127.0.0.1";
    cfg.port = 0U;
    tfm::media::HttpApiServer server{cfg, router};
    ASSERT_TRUE(server.start());
    ASSERT_TRUE(server.start()); // Idempotent.
    const std::uint16_t port{server.boundPort()};
    ASSERT_GT(port, 0U);

    auto roundTrip = [port](const std::string& reqBytes) {
#if defined(_WIN32)
        const SOCKET s{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
        if (s == INVALID_SOCKET) {
            return std::string{};
        }
#else
        const int s{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
        if (s < 0) {
            return std::string{};
        }
#endif
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        std::string resp{};
        if (connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
#if defined(_WIN32)
            send(s, reqBytes.data(), static_cast<int>(reqBytes.size()), 0);
            std::array<char, 1024U> buf{};
            for (;;) {
                const int n{recv(s, buf.data(), static_cast<int>(buf.size()), 0)};
                if (n <= 0) {
                    break;
                }
                resp.append(buf.data(), static_cast<std::size_t>(n));
            }
            closesocket(s);
#else
            send(s, reqBytes.data(), reqBytes.size(), 0);
            std::array<char, 1024U> buf{};
            for (;;) {
                const auto n{recv(s, buf.data(), buf.size(), 0)};
                if (n <= 0) {
                    break;
                }
                resp.append(buf.data(), static_cast<std::size_t>(n));
            }
            close(s);
#endif
        } else {
#if defined(_WIN32)
            closesocket(s);
#else
            close(s);
#endif
        }
        return resp;
    };

    const std::string health{roundTrip("GET /api/v1/health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")};
    EXPECT_NE(health.find("HTTP/1.1 200 OK"), std::string::npos);
    EXPECT_NE(health.find("{\"ok\":true}"), std::string::npos);

    const std::string unauth{roundTrip("POST /api/v1/queue/scan HTTP/1.1\r\n\r\n")};
    EXPECT_NE(unauth.find("HTTP/1.1 401 Unauthorized"), std::string::npos);

    const std::string queued{roundTrip(
        "POST /api/v1/queue/scan HTTP/1.1\r\napi-key: tok-xyz\r\nContent-Length: 2\r\n\r\n{}")};
    EXPECT_NE(queued.find("HTTP/1.1 202 Accepted"), std::string::npos);
    EXPECT_EQ(sink.seen.size(), 1U);

    server.stop();
    EXPECT_FALSE(server.isRunning());
    EXPECT_EQ(server.boundPort(), 0U);
}

TEST(HttpApiRouterTests, BoundedApiJobQueueDrainsFifoHandlesErrorsAndBackpressure) {
    // 1. Stopped queue enforces maxPending (429), then drains FIFO once started.
    std::vector<std::string> seen{};
    tfm::media::ApiJobQueueConfig cfg{};
    cfg.maxPending = 2U;
    cfg.maxHistory = 2U;
    tfm::media::BoundedApiJobQueue queue{
        cfg, [&seen](tfm::media::ApiJobKind, std::string_view payload) {
            if (payload == "fail") {
                return false;
            }
            if (payload == "throw") {
                throw std::runtime_error("boom");
            }
            seen.push_back(std::string{payload});
            return true;
        }};

    EXPECT_TRUE(queue.enqueue(tfm::media::ApiJobKind::Scan, "first").accepted);
    EXPECT_TRUE(queue.enqueue(tfm::media::ApiJobKind::Scrape, "second").accepted);
    EXPECT_FALSE(queue.enqueue(tfm::media::ApiJobKind::Rename, "overflow").accepted);

    queue.start();
    queue.start(); // Idempotent.
    queue.stop();
    ASSERT_EQ(seen.size(), 2U);
    EXPECT_EQ(seen[0], "first");
    EXPECT_EQ(seen[1], "second");

    // 2. Recovers after drain and tracks failed / throwing jobs + history ring cap.
    queue.start();
    EXPECT_TRUE(queue.enqueue(tfm::media::ApiJobKind::Subs, "fail").accepted);
    EXPECT_TRUE(queue.enqueue(tfm::media::ApiJobKind::Export, "throw").accepted);
    queue.stop();

    const std::string status{queue.statusJson()};
    EXPECT_NE(status.find("\"queued\":0"), std::string::npos);
    EXPECT_NE(status.find("\"completed\":2"), std::string::npos);
    EXPECT_NE(status.find("\"failed\":2"), std::string::npos);
    EXPECT_NE(status.find("\"history\":2"), std::string::npos);
}

TEST(HttpApiRouterTests, HttpApiServerSupportsDualStackIpv6HostnamesAndInvalidHost) {
    StubJobSink sink{};
    tfm::media::HttpApiRouter router{tfm::media::ApiAuthConfig{"secret"}, sink};

    // Invalid host fails cleanly without starting or leaking sockets.
    tfm::media::HttpServerConfig badCfg{};
    badCfg.host = "not a valid host !!!";
    badCfg.port = 0U;
    tfm::media::HttpApiServer badSrv{badCfg, router};
    EXPECT_FALSE(badSrv.start());
    EXPECT_FALSE(badSrv.isRunning());
    EXPECT_EQ(badSrv.boundPort(), 0U);

    // Hostname resolution (`localhost:0`).
    tfm::media::HttpServerConfig localCfg{};
    localCfg.host = "localhost";
    localCfg.port = 0U;
    tfm::media::HttpApiServer localSrv{localCfg, router};
    ASSERT_TRUE(localSrv.start());
    EXPECT_TRUE(localSrv.isRunning());
    EXPECT_GT(localSrv.boundPort(), 0U);
    localSrv.stop();

    // IPv6 loopback (`::1:0`) and bracketed (`[::1]:0`) when host IPv6 is enabled.
    tfm::media::HttpServerConfig v6Cfg{};
    v6Cfg.host = "::1";
    v6Cfg.port = 0U;
    v6Cfg.dualStack = true;
    tfm::media::HttpApiServer v6Srv{v6Cfg, router};
    if (v6Srv.start()) {
        EXPECT_GT(v6Srv.boundPort(), 0U);
        v6Srv.stop();

        tfm::media::HttpServerConfig brCfg{};
        brCfg.host = "[::1]";
        brCfg.port = 0U;
        brCfg.dualStack = false;
        tfm::media::HttpApiServer brSrv{brCfg, router};
        ASSERT_TRUE(brSrv.start());
        EXPECT_GT(brSrv.boundPort(), 0U);
        brSrv.stop();
    }
}

TEST(HttpApiRouterTests, JobHistoryLookupDuplicateAuthAndRequestIdEcho) {
    tfm::media::BoundedApiJobQueue queue{
        tfm::media::ApiJobQueueConfig{4U, 2U},
        [](tfm::media::ApiJobKind, std::string_view payload) {
            return payload != "fail";
        }};
    tfm::media::HttpApiRouter router{tfm::media::ApiAuthConfig{"secret"}, queue};

    // 1. Queued job lookup before worker starts.
    const auto q1{queue.enqueue(tfm::media::ApiJobKind::Scan, "ok")};
    const auto q2{queue.enqueue(tfm::media::ApiJobKind::Export, "fail")};
    ASSERT_TRUE(q1.accepted);
    ASSERT_TRUE(q2.accepted);

    tfm::media::ApiRequest req{};
    req.method = "GET";
    req.path = "/api/v1/jobs/" + q1.jobId;
    req.headers = {{"api-key", "secret"}, {"X-Request-Id", "req-1.2_a"}};
    const auto rQueued{router.handle(req)};
    EXPECT_EQ(rQueued.statusCode, 200U);
    EXPECT_EQ(rQueued.requestId, "req-1.2_a");
    EXPECT_NE(rQueued.body.find("\"state\":\"queued\""), std::string::npos);
    EXPECT_NE(tfm::media::HttpApiRouter::formatHttpResponse(rQueued)
                  .find("X-Request-Id: req-1.2_a\r\n"),
              std::string::npos);

    // 2. Drain queue -> completed and failed states visible, unknown returns 404.
    queue.start();
    queue.stop();

    const auto rDone{router.handle(req)};
    EXPECT_EQ(rDone.statusCode, 200U);
    EXPECT_NE(rDone.body.find("\"state\":\"completed\""), std::string::npos);

    req.path = "/api/v1/jobs/" + q2.jobId;
    const auto rFail{router.handle(req)};
    EXPECT_EQ(rFail.statusCode, 200U);
    EXPECT_NE(rFail.body.find("\"state\":\"failed\""), std::string::npos);

    req.path = "/api/v1/jobs/job-999";
    const auto rMiss{router.handle(req)};
    EXPECT_EQ(rMiss.statusCode, 404U);
    EXPECT_EQ(rMiss.requestId, "req-1.2_a");

    // 3. Invalid job id (400) and wrong method (405).
    req.path = "/api/v1/jobs/bad!id";
    EXPECT_EQ(router.handle(req).statusCode, 400U);
    req.path = "/api/v1/jobs/" + q1.jobId;
    req.method = "POST";
    EXPECT_EQ(router.handle(req).statusCode, 405U);
    req.method = "GET";

    // 4. Duplicate auth headers: both matching -> 200; conflicting -> 401 (fail closed).
    req.headers = {{"api-key", "secret"}, {"X-Api-Key", "secret"}};
    EXPECT_EQ(router.handle(req).statusCode, 200U);
    req.headers = {{"api-key", "secret"}, {"X-Api-Key", "wrong"}};
    EXPECT_EQ(router.handle(req).statusCode, 401U);
    req.headers = {};
    EXPECT_EQ(router.handle(req).statusCode, 401U);

    // 5. Invalid / CRLF / oversized X-Request-Id is dropped safely.
    req.headers = {{"api-key", "secret"}, {"X-Request-Id", "bad\r\ninject"}};
    EXPECT_TRUE(router.handle(req).requestId.empty());
    req.headers = {{"api-key", "secret"}, {"X-Request-Id", std::string(65U, 'a')}};
    EXPECT_TRUE(router.handle(req).requestId.empty());
}

} // namespace
