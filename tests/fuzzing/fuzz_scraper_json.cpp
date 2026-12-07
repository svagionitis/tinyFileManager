/// @file fuzz_scraper_json.cpp
/// @brief libFuzzer harness for ScraperCore JsonLite bounded-depth parser.
#include <cstddef>
#include <cstdint>

#include <string>

#include "JsonLite.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size == 0U)) {
        return 0;
    }

    std::string text{};
    text.reserve(size);
    for (std::size_t i{0U}; i < size; ++i) {
        text.push_back(static_cast<char>(data[i]));
    }

    tfm::scraper::JsonValue root{};
    static_cast<void>(tfm::scraper::JsonLite::parse(text, root));
    return 0;
}
