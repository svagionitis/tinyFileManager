/// @file IHttpClient.h
/// @brief Abstract HTTP client seam decoupling ScraperCore from OS/TLS transport stacks.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::scraper {

/// @struct HttpRequest
/// @brief Outbound HTTP GET request specification.
struct HttpRequest final {
    std::string url{};                                        ///< Full request URL.
    std::vector<std::pair<std::string, std::string>> headers{}; ///< Optional HTTP headers.
    std::size_t maxBodyBytes{16U * 1024U * 1024U};            ///< Maximum accepted response bytes.
    std::uint32_t timeoutMs{10000U};                          ///< Request timeout in milliseconds.
};

/// @struct HttpResponse
/// @brief Inbound HTTP response returned by IHttpClient::get().
struct HttpResponse final {
    std::string body{};                  ///< Raw UTF-8 or binary response body.
    std::uint32_t retryAfterSec{0U};     ///< Parsed Retry-After seconds on HTTP 429 (0 if absent).
    std::uint16_t statusCode{0U};        ///< HTTP status code (0 indicates transport failure).
};

/// @class IHttpClient
/// @brief Pure virtual HTTP client interface (mocked offline in tests).
class IHttpClient {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~IHttpClient() = default;

    /// @brief Execute an HTTP GET request.
    /// @param[in] req Request URL, headers, timeout, and body cap.
    /// @param[out] outResp Populated response.
    /// @return True if an HTTP response was received; false on transport/timeout error.
    [[nodiscard]] virtual bool get(const HttpRequest& req, HttpResponse& outResp) = 0;

    /// @brief Execute an HTTP POST request with a UTF-8 request body.
    /// @param[in] req Request URL, headers, timeout, and body cap.
    /// @param[in] body UTF-8 request body (e.g. JSON payload).
    /// @param[out] outResp Populated response.
    /// @return True if an HTTP response was received; false on transport/timeout error.
    [[nodiscard]] virtual bool post(const HttpRequest& req,
                                    std::string_view body,
                                    HttpResponse& outResp) {
        (void)req;
        (void)body;
        outResp = HttpResponse{};
        return false;
    }
};

} // namespace tfm::scraper
