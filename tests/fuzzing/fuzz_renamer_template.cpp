/// @file fuzz_renamer_template.cpp
/// @brief libFuzzer harness for FileCore RenamerEngine and RelativePath validation.
#include <cstddef>
#include <cstdint>

#include <string>

#include "FileValueObjects.h"
#include "RenamerEngine.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size == 0U)) {
        return 0;
    }

    std::string input{};
    input.reserve(size);
    for (std::size_t i{0U}; i < size; ++i) {
        input.push_back(static_cast<char>(data[i]));
    }

    tfm::file::RenameMetadata meta{};
    meta.title = "The Matrix";
    meta.year = 1999U;
    meta.resolution = "1080p";
    meta.codec = "x265";
    meta.season = 1U;
    meta.episode = 2U;

    std::string rendered{};
    static_cast<void>(tfm::file::RenamerEngine::renderTemplate(input, meta, "mkv", rendered));
    static_cast<void>(tfm::file::RenamerEngine::sanitizeSegment(input));
    static_cast<void>(tfm::file::RelativePath::create(input));
    return 0;
}
