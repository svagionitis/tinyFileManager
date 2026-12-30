/// @file fuzz_http_utils.cpp
/// @brief libFuzzer harness for HttpClientUtils URL, header, Retry-After, and SSRF parsers.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "HttpClientUtils.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > (64U * 1024U))) {
        return 0;
    }
    const std::string_view view{reinterpret_cast<const char*>(data), size};
    (void)tfm::scraper::hasCrlfOrNul(view);
    (void)tfm::scraper::isSensitiveHeader(view);
    (void)tfm::scraper::isBlockedIpLiteral(view);
    (void)tfm::scraper::isValidHeaderPair(view, view);

    std::uint32_t retrySec{0U};
    (void)tfm::scraper::parseRetryAfterLine(view, retrySec);

    tfm::scraper::ParsedHttpUrl parsed{};
    if (tfm::scraper::parseHttpUrl(view, parsed)) {
        std::string resolved{};
        (void)tfm::scraper::resolveRedirectUrl(parsed, view, resolved);
        (void)tfm::scraper::isSameOrigin(parsed, parsed);
    }
    return 0;
}
