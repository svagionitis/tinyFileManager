/// @file NullHttpClient.h
/// @brief Reusable offline IHttpClient stub that rejects all outbound requests.
#pragma once

#include <string_view>

#include "IHttpClient.h"

namespace tfm::scraper {

/// @class NullHttpClient
/// @brief Offline/disabled IHttpClient returning false with statusCode 0.
class NullHttpClient final : public IHttpClient {
public:
    /// @brief Always fails without performing network I/O.
    [[nodiscard]] bool get(const HttpRequest& req, HttpResponse& outResp) override {
        (void)req;
        outResp = HttpResponse{};
        return false;
    }

    /// @brief Always fails without performing network I/O.
    [[nodiscard]] bool post(const HttpRequest& req,
                            std::string_view body,
                            HttpResponse& outResp) override {
        (void)req;
        (void)body;
        outResp = HttpResponse{};
        return false;
    }
};

} // namespace tfm::scraper
