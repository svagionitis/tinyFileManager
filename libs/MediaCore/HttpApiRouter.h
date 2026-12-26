/// @file HttpApiRouter.h
/// @brief Zero-Qt bounded HTTP/1.1 REST parser, constant-time api-key auth, and job queue router.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::media {

/// @enum ApiJobKind
/// @brief Remote automation job types triggered via POST /api/v1/queue/*.
enum class ApiJobKind : std::uint8_t {
    Scan = 0U,
    Scrape,
    Rename,
    Subs,
    Export,
    PostProcess
};

/// @struct ApiRequest
/// @brief Parsed HTTP/1.1 request envelope.
struct ApiRequest final {
    std::string method{};
    std::string path{};
    std::vector<std::pair<std::string, std::string>> headers{};
    std::string body{};
};

/// @struct ApiResponse
/// @brief HTTP/1.1 response envelope produced by HttpApiRouter::handle().
struct ApiResponse final {
    std::uint16_t statusCode{200U};
    std::string contentType{"application/json"};
    std::string body{};
    std::string requestId{};
};

/// @struct ApiAuthConfig
/// @brief Authentication settings (empty apiKey fails closed with 401 on protected routes).
struct ApiAuthConfig final {
    std::string apiKey{};
};

/// @struct ApiQueueResult
/// @brief Result returned by IApiJobSink::enqueue().
struct ApiQueueResult final {
    bool accepted{false};
    std::string jobId{};
    std::string message{};
};

/// @class IApiJobSink
/// @brief Seam interface receiving remote queue triggers and supplying status JSON.
class IApiJobSink {
public:
    virtual ~IApiJobSink() = default;

    /// @brief Enqueue an asynchronous job of kind with optional JSON payload body.
    [[nodiscard]] virtual ApiQueueResult enqueue(ApiJobKind kind,
                                                 std::string_view jsonBody) = 0;

    /// @brief Return a serialized JSON snapshot of active/queued jobs.
    [[nodiscard]] virtual std::string statusJson() const = 0;

    /// @brief Return JSON status for a single job id, or empty string if unknown/expired.
    [[nodiscard]] virtual std::string jobStatusJson(std::string_view jobId) const {
        (void)jobId;
        return {};
    }
};

/// @class HttpApiRouter
/// @brief Pure C++17 bounded HTTP/1.1 parser, fail-closed api-key guard, and REST dispatcher.
class HttpApiRouter final {
public:
    static constexpr std::size_t kMaxHeaderBytes{16U * 1024U};
    static constexpr std::size_t kMaxBodyBytes{64U * 1024U};
    static constexpr std::size_t kMaxHeaders{64U};

    /// @brief Construct a router bound to an auth config and non-owning job sink.
    HttpApiRouter(ApiAuthConfig auth, IApiJobSink& sink);

    /// @brief Parse raw HTTP/1.1 request bytes with strict size, header, and path bounds.
    /// @param[out] outStatus Suggested HTTP error status (400 or 413) when returning false.
    [[nodiscard]] static bool parseHttpRequest(std::string_view raw,
                                               ApiRequest& outReq,
                                               std::uint16_t& outStatus);

    /// @brief Verify api-key or X-Api-Key header against expected secret in constant time.
    [[nodiscard]] static bool verifyApiKey(const ApiRequest& req,
                                           std::string_view expectedKey) noexcept;

    /// @brief Route and authorize a parsed ApiRequest, returning an ApiResponse.
    [[nodiscard]] ApiResponse handle(const ApiRequest& req) const;

    /// @brief Parse raw bytes and handle in one step (maps parse errors to 400/413 JSON).
    [[nodiscard]] ApiResponse handleRaw(std::string_view raw) const;

    /// @brief Serialize an ApiResponse into an RFC 9112 HTTP/1.1 wire payload.
    [[nodiscard]] static std::string formatHttpResponse(const ApiResponse& resp);

private:
    ApiAuthConfig auth_{};
    IApiJobSink& sink_;
};

} // namespace tfm::media
