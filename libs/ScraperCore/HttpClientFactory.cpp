/// @file HttpClientFactory.cpp
/// @brief Factory selecting the compiled HTTP/TLS backend (libcurl or WinHTTP).
#include "HttpClientConfig.h"

#include <memory>

#if defined(TFM_HAS_CURL)
#include "CurlHttpClient.h"
#elif defined(_WIN32) && defined(TFM_HAS_WINHTTP)
#include "WinHttpClient.h"
#endif

namespace tfm::scraper {

std::unique_ptr<IHttpClient> makeHttpClient(const HttpClientConfig& config) {
#if defined(TFM_HAS_CURL)
    return std::make_unique<CurlHttpClient>(config);
#elif defined(_WIN32) && defined(TFM_HAS_WINHTTP)
    return std::make_unique<WinHttpClient>(config);
#else
    (void)config;
    return nullptr;
#endif
}

bool hasHttpBackend() noexcept {
#if defined(TFM_HAS_CURL) || (defined(_WIN32) && defined(TFM_HAS_WINHTTP))
    return true;
#else
    return false;
#endif
}

} // namespace tfm::scraper
