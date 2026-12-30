/// @file fuzz_subtitle_codec.cpp
/// @brief libFuzzer harness for SrtCodec and SubtitleEncoding normalization.
#include <cstddef>
#include <cstdint>

#include <string_view>
#include <vector>

#include "SrtCodec.h"
#include "SubtitleEncoding.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > (256U * 1024U))) {
        return 0;
    }
    const std::string_view view{reinterpret_cast<const char*>(data), size};

    std::uint64_t tsMs{0U};
    (void)tfm::media::SrtCodec::parseTimestamp(view, tsMs);

    std::vector<tfm::media::SubtitleCue> cues{};
    (void)tfm::media::SrtCodec::parseSrt(view, cues);

    (void)tfm::scraper::isValidUtf8(view);
    (void)tfm::scraper::detectSubtitleEncoding(view, tfm::scraper::SubtitleEncoding::Windows1252);
    (void)tfm::scraper::normalizeSubtitleUtf8(
        view, tfm::scraper::SubtitleEncoding::Auto, tfm::scraper::SubtitleEncoding::Windows1252);
    return 0;
}
