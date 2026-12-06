/// @file MockHttpClient.h
/// @brief Recorded HTTP fixture client for offline scraper unit tests.
#pragma once

#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace tfm::test {

/// @struct MockHttpResponse
/// @brief Canned HTTP response returned by MockHttpClient.
struct MockHttpResponse final {
    std::string body{};          ///< Raw response payload bytes as UTF-8/binary string.
    std::uint16_t statusCode{0}; ///< HTTP status code (e.g. 200, 404, 429; 0 = network fault).
};

/// @class MockHttpClient
/// @brief Deterministic offline HTTP stub for testing scrapers without network access.
class MockHttpClient final {
public:
    /// @brief Register a canned response for an exact URL.
    /// @param[in] url Request URL key.
    /// @param[in] response Canned status code and payload.
    void registerGet(std::string url, MockHttpResponse response);

    /// @brief Execute a simulated HTTP GET request.
    /// @param[in] url Target URL.
    /// @return Registered MockHttpResponse, or status 404 if unregistered.
    [[nodiscard]] MockHttpResponse get(std::string_view url);

    /// @brief Return the ordered list of requested URLs.
    /// @return Const reference to recorded request URLs.
    [[nodiscard]] const std::vector<std::string>& requests() const noexcept;

    /// @brief Clear recorded request history.
    void clearRequests() noexcept;

private:
    std::map<std::string, MockHttpResponse, std::less<>> fixtures_{};
    std::vector<std::string> requestLog_{};
};

} // namespace tfm::test
