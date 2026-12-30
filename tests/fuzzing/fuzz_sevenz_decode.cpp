/// @file fuzz_sevenz_decode.cpp
/// @brief libFuzzer harness for built-in LZMA SDK .7z decoder.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "SevenZDecode.h"
#include "SubtitleArchive.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > (2U * 1024U * 1024U))) {
        return 0;
    }
    const std::string_view raw{reinterpret_cast<const char*>(data), size};
    std::vector<tfm::scraper::ArchiveEntry> entries{};
    (void)tfm::scraper::list7zEntries(raw, entries);

    std::vector<std::uint8_t> out{};
    (void)tfm::scraper::extract7zEntry(raw, 0U, 256U * 1024U, out);

    std::string text{};
    (void)tfm::scraper::extractBest7zSub(raw, tfm::scraper::ArchiveSelectQuery{}, 256U * 1024U,
                                         text);
    return 0;
}
