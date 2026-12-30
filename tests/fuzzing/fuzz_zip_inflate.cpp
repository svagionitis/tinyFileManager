/// @file fuzz_zip_inflate.cpp
/// @brief libFuzzer harness for bounded RFC 1951 ZipInflate decompressor.
#include <cstddef>
#include <cstdint>

#include <vector>

#include "ZipInflate.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > (2U * 1024U * 1024U))) {
        return 0;
    }
    std::vector<std::uint8_t> out{};
    (void)tfm::scraper::inflateDeflate(data, size, 256U * 1024U, out);
    return 0;
}
