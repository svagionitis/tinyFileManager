/// @file MockHttpClient.cpp
/// @brief Implementation of MockHttpClient for offline scraper tests.
#include "MockHttpClient.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::test {

void MockHttpClient::registerGet(std::string url, MockHttpResponse response) {
    fixtures_[std::move(url)] = std::move(response);
}

MockHttpResponse MockHttpClient::get(std::string_view url) {
    requestLog_.emplace_back(url);
    const auto it{fixtures_.find(url)};
    if (it == fixtures_.end()) {
        MockHttpResponse notFound{};
        notFound.statusCode = 404U;
        return notFound;
    }
    return it->second;
}

const std::vector<std::string>& MockHttpClient::requests() const noexcept {
    return requestLog_;
}

void MockHttpClient::clearRequests() noexcept {
    requestLog_.clear();
}

} // namespace tfm::test
