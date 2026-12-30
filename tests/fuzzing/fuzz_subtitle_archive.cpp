/// @file fuzz_subtitle_archive.cpp
/// @brief libFuzzer harness for SubtitleArchive PKZIP framing and safe selection.
#include <cstddef>
#include <cstdint>

#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "SubtitleArchive.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > (2U * 1024U * 1024U))) {
        return 0;
    }
    const std::string_view raw{reinterpret_cast<const char*>(data), size};
    (void)tfm::scraper::sniffArchiveKind(raw);

    std::vector<tfm::scraper::ArchiveEntry> entries{};
    if (tfm::scraper::listZipEntries(raw, entries)) {
        for (const tfm::scraper::ArchiveEntry& e : entries) {
            if (!tfm::scraper::isSafeArchiveEntry(e.name)) {
                std::abort();
            }
        }
    }

    std::string outText{};
    std::string entryName{};
    (void)tfm::scraper::extractBestZipSub(
        raw, tfm::scraper::ArchiveSelectQuery{}, 256U * 1024U, outText, &entryName);
    return 0;
}
