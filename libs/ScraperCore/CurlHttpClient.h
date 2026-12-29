/// @file CurlHttpClient.h
/// @brief Cross-platform libcurl implementation of IHttpClient with SSRF/DNS pinning.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

#include "HttpClientConfig.h"
#include "IHttpClient.h"

namespace tfm::scraper {

/// @class CurlHttpClient
/// @brief Thread-safe per-request libcurl HTTP/TLS client with manual SSRF-checked redirects.
class CurlHttpClient final : public IHttpClient {
public:
    /// @brief Construct a CurlHttpClient with transport and SSRF policy settings.
    explicit CurlHttpClient(HttpClientConfig config = {});

    /// @brief Execute an HTTP GET request.
    [[nodiscard]] bool get(const HttpRequest& req, HttpResponse& outResp) override;

    /// @brief Execute an HTTP POST request with a UTF-8 body.
    [[nodiscard]] bool post(const HttpRequest& req,
                            std::string_view body,
                            HttpResponse& outResp) override;

private:
    [[nodiscard]] bool execRequest(bool isPost,
                                   const HttpRequest& req,
                                   std::string_view body,
                                   HttpResponse& outResp);

    void emitLog(std::string_view method,
                 std::string_view host,
                 std::uint16_t statusCode,
                 std::uint32_t elapsedMs,
                 std::size_t bodyBytes,
                 std::string_view error) const;

    HttpClientConfig config_{};
};

} // namespace tfm::scraper
