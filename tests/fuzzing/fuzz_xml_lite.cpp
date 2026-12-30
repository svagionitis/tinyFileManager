/// @file fuzz_xml_lite.cpp
/// @brief libFuzzer harness for bounded-depth XmlLite DOM parser and entity decoder.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "XmlLite.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > (256U * 1024U))) {
        return 0;
    }
    const std::string_view input{reinterpret_cast<const char*>(data), size};
    tfm::media::XmlNode root{};
    if (tfm::media::XmlLite::parse(input, root) == tfm::media::XmlError::Ok) {
        (void)tfm::media::XmlLite::serialize(root);
    }
    (void)tfm::media::XmlLite::unescapeXml(input);
    return 0;
}
